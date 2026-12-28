/* Static constructors, the heap, an interrupt and a semaphore on each runtime. */
#include "components/cmsis/cm33.h"
#include "components/runtime/api.h"
#include "components/runtime/semaphore.h"
#include "components/runtime/time.h"
#include <stdio.h>

namespace
{

/* CMSDK APB timer 1 of the AN505 image, clocked at 20 MHz. */
class Timer
{
  public:
    Timer()
    {
        sf_sem_init(&expired_, 0, 1);
    }

    bool wait(uint32_t ms)
    {
        regs[1] = regs[2] = ms * (sf_clock_get_hz(SF_CLOCK_HCLK) / 1000u);
        regs[0] = 9; /* Enable the counter and its interrupt. */
        return sf_sem_take(&expired_, 10 * ms);
    }

    void interrupt()
    {
        regs[0] = 0;
        regs[3] = 1;
        sf_sem_give(&expired_);
    }

  private:
    volatile uint32_t *const regs = reinterpret_cast<volatile uint32_t *>(0x50001000u);
    sf_sem_t expired_ = {};
};

struct Shape {
    virtual ~Shape() = default;
    virtual int area() const = 0;
};

struct Square final : Shape {
    explicit Square(int side) : side_(side)
    {
    }
    int area() const override
    {
        return side_ * side_;
    }
    int side_;
};

/* Startup prepares the heap before it runs constructors. */
Shape *const shape = new Square(6);
const int area = shape->area();
Timer timer;

} // namespace

extern "C" void TIMER1_IRQHandler(void)
{
    timer.interrupt();
}

int sf_app_main(void)
{
    static const Square local(area);
    delete shape;
    if (local.area() != 36 * 36 || __get_PRIMASK()) {
        return 1;
    }
    NVIC_SetPriority(TIMER1_IRQn, 5);
    NVIC_EnableIRQ(TIMER1_IRQn);
    for (int i = 0; i < 3; ++i) {
        if (!timer.wait(5)) {
            return 2;
        }
        sf_sleep_ms(2);
    }
    printf("C++ ready\n");
    return 0;
}

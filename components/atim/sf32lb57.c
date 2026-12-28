#include "components/atim/internal.h"

static struct sf_atim first, second;
const sf_atim_controller_t sf_atim1 = {hwp_atim1, ATIM1_IRQn, SF_GATE_ATIM1, 1, &first};
const sf_atim_controller_t sf_atim2 = {hwp_atim2, ATIM2_IRQn, SF_GATE_ATIM2, 2, &second};

bool sf_atim_hw_valid(const sf_atim_controller_t *controller)
{
    return controller == &sf_atim1 || controller == &sf_atim2;
}

void ATIM1_IRQHandler(void)
{
    sf_atim_irq(&first);
}

void ATIM2_IRQHandler(void)
{
    sf_atim_irq(&second);
}

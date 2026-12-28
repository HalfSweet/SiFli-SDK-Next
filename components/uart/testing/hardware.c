#include "ll_usart.h"
#include "components/clock/gate.h"

USART_TypeDef usart2, usart3;
uint64_t fake_gates;

void sf_clock_enable(sf_gate_t gate)
{
    fake_gates |= 1ULL << gate;
}

void sf_clock_disable(sf_gate_t gate)
{
    fake_gates &= ~(1ULL << gate);
}

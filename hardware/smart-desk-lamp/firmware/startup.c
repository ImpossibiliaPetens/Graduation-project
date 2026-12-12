#include <stdint.h>

extern uint32_t _estack, _sidata, _sdata, _edata, _sbss, _ebss;
int main(void);
void SysTick_Handler(void);
void TIM3_IRQHandler(void);
void EXTI15_10_IRQHandler(void);

void Reset_Handler(void)
{
    uint32_t *source = &_sidata, *target = &_sdata;
    while (target < &_edata) *target++ = *source++;
    for (target = &_sbss; target < &_ebss; ) *target++ = 0;
    main();
    for (;;) { }
}

static void Default_Handler(void) { for (;;) { } }

/* 16 core exceptions + 43 STM32F103 interrupts */
__attribute__((section(".isr_vector"), used))
static void (*const vectors[16 + 43])(void) = {
    (void (*)(void))&_estack, Reset_Handler,
    Default_Handler, Default_Handler, Default_Handler, Default_Handler, Default_Handler,
    0, 0, 0, 0,
    Default_Handler, Default_Handler, 0, Default_Handler, SysTick_Handler,
    [16 + 0  ... 16 + 28] = Default_Handler,
    [16 + 29] = TIM3_IRQHandler,
    [16 + 30 ... 16 + 39] = Default_Handler,
    [16 + 40] = EXTI15_10_IRQHandler,
    [16 + 41 ... 16 + 42] = Default_Handler,
};

#pragma once
#include <stdint.h>
typedef struct { uint32_t CNT; } TIM_TypeDef;
extern TIM_TypeDef adapter_tim17;
#define TIM17 (&adapter_tim17)
static inline uint32_t LL_TIM_GetCounter(const TIM_TypeDef* timer) { return timer->CNT; }
static inline void LL_TIM_SetPrescaler(TIM_TypeDef* timer, uint32_t value) { (void)timer; (void)value; }
static inline void LL_TIM_SetAutoReload(TIM_TypeDef* timer, uint32_t value) { (void)timer; (void)value; }
static inline void LL_TIM_GenerateEvent_UPDATE(TIM_TypeDef* timer) { timer->CNT = 0; }
static inline void LL_TIM_EnableCounter(TIM_TypeDef* timer) { (void)timer; }

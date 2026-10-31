#pragma once
#include <stdint.h>
#include <stddef.h>
extern uint32_t fakeMillis;
inline uint32_t millis(){return fakeMillis;}
struct SerialStub {template<class... T>void printf(const char*,T...){} };
extern SerialStub Serial;
extern void (*touchIsr)();
inline void attachInterrupt(int,void(*fn)(),int){touchIsr=fn;}
inline int digitalPinToInterrupt(int p){return p;}
inline long map(long x,long inMin,long inMax,long outMin,long outMax){return (x-inMin)*(outMax-outMin)/(inMax-inMin)+outMin;}
#define FALLING 1

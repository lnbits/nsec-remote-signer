#pragma once
#include <array>
#include <stddef.h>
#include <stdint.h>
struct WireStub {
    std::array<uint8_t,8> report{};size_t length=8,offset=0,reads=0;uint8_t status=0;
    bool begin(uint8_t,uint8_t){return true;}
    void beginTransmission(uint8_t){}
    size_t write(const uint8_t*,size_t n){return n;}
    uint8_t endTransmission(){return status;}
    size_t requestFrom(uint8_t,size_t){offset=0;++reads;return length;}
    int read(){return report[offset++];}
    int available(){return int(length-offset);}
};
extern WireStub Wire;

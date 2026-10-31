#include "AXS15231B_touch.h"
#include <cassert>
#include <iostream>
uint32_t fakeMillis=0;SerialStub Serial;WireStub Wire;void(*touchIsr)()=nullptr;
static void report(unsigned fingers,unsigned event,unsigned x=150,unsigned y=200) {
    Wire.report={0,uint8_t(fingers),uint8_t((event<<6)|(x>>8)),uint8_t(x),uint8_t(y>>8),uint8_t(y),0,0};
    Wire.length=8;Wire.status=0;
}
int main() {
    AXS15231B_Touch touch(8,4,3,0x3b,0);touch.enOffsetCorrection(true);touch.setOffsets(0,319,319,0,479,479);assert(touch.begin());
    assert(!touch.touched());assert(Wire.reads==0);
    report(1,0);touchIsr();assert(touch.touched());assert(Wire.reads==1);
    // Repeated LVGL polls and missing IRQs during one contact cannot fabricate lifts.
    for(unsigned t=1;t<100;++t){fakeMillis=t;report(1,2);assert(touch.touched());}
    assert(Wire.reads==10);
    // A release is polled even if its interrupt was lost. Coordinates stay put.
    fakeMillis=100;report(0,0,0,0);assert(!touch.touched());uint16_t x,y;touch.readData(&x,&y);assert(x==150 && y==200);
    // Fast separate taps are distinct, without a debounce lockout.
    fakeMillis=110;report(1,0);touchIsr();assert(touch.touched());
    fakeMillis=120;report(1,1);touchIsr();assert(!touch.touched());
    fakeMillis=130;report(1,0);touchIsr();assert(touch.touched());
    // Truncated/failed transactions are not transient false release/press edges.
    fakeMillis=140;Wire.length=3;assert(touch.touched());
    fakeMillis=150;Wire.status=2;assert(touch.touched());
    fakeMillis=160;report(1,2);assert(touch.touched());
    fakeMillis=170;Wire.length=0;assert(touch.touched());
    fakeMillis=260;assert(!touch.touched()); // bounded failure cannot stick other controls
    fakeMillis=270;report(0,0);touchIsr();assert(!touch.touched());
    // Invalid events/finger counts never introduce an idle press.
    fakeMillis=280;report(1,3);touchIsr();assert(!touch.touched());
    fakeMillis=290;report(2,0);touchIsr();assert(!touch.touched());
    // Correct event bits: low X bits must not be mistaken for a lift code.
    fakeMillis=300;report(1,2,0x12f,200);touchIsr();assert(touch.touched());
    fakeMillis=310;report(1,1,0x12f,200);touchIsr();assert(!touch.touched());
    fakeMillis=0xfffffff8;report(1,0);touchIsr();assert(touch.touched());
    fakeMillis=5;report(0,0);assert(!touch.touched());
    std::cout<<"PASS: actual touch driver IRQ gaps, lift reports, fast taps, I2C failures, event bits and wraparound\n";
}

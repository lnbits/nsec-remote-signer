#include "pin_keypad.h"
#include "wifi_keyboard.h"
#include "AXS15231B_touch.h"
#include <cassert>
#include <cstring>
#include <iostream>
uint32_t fakeMillis=0;SerialStub Serial;WireStub Wire;void(*touchIsr)()=nullptr;
static AXS15231B_Touch touch(8,4,3,0x3b,0);
static void input(lv_indev_drv_t*,lv_indev_data_t* data) {
    data->state=touch.touched()?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;
    uint16_t x,y;touch.readData(&x,&y);data->point={lv_coord_t(x),lv_coord_t(y)};
}
static void advance(unsigned ms) {
    for(unsigned i=0;i<ms;++i) {
        ++fakeMillis;
        // Controller contact reports arrive less frequently than LVGL polls.
        // With the old IRQ-as-state driver, these create repeated false taps.
        if(Wire.report[1]==1 && fakeMillis%20==0)touchIsr();
        lv_tick_inc(1);lv_timer_handler();
    }
}
static uint16_t button(lv_obj_t* kb,const char* text) {
    for(uint16_t i=0;;++i){const char* candidate=lv_btnmatrix_get_btn_text(kb,i);assert(candidate);if(!strcmp(candidate,text))return i;}
}
static void contact(lv_obj_t* kb,const char* text,bool down) {
    auto* matrix=(lv_btnmatrix_t*)kb;auto area=matrix->button_areas[button(kb,text)];lv_area_t bounds;lv_obj_get_coords(kb,&bounds);
    unsigned x=bounds.x1+(area.x1+area.x2)/2,y=bounds.y1+(area.y1+area.y2)/2;
    Wire.report={0,uint8_t(down?1:0),uint8_t(x>>8),uint8_t(x),uint8_t(y>>8),uint8_t(y),0,0};touchIsr();
}
int main() {
    touch.setOffsets(0,319,319,0,479,479);assert(touch.begin());lv_init();
    static lv_color_t pixels[320];static lv_disp_draw_buf_t draw;lv_disp_draw_buf_init(&draw,pixels,nullptr,320);
    static lv_disp_drv_t display;lv_disp_drv_init(&display);display.hor_res=320;display.ver_res=480;display.draw_buf=&draw;
    display.flush_cb=[](lv_disp_drv_t* d,const lv_area_t*,lv_color_t*){lv_disp_flush_ready(d);};lv_disp_drv_register(&display);
    static lv_indev_drv_t pointer;lv_indev_drv_init(&pointer);pointer.type=LV_INDEV_TYPE_POINTER;pointer.read_cb=input;lv_indev_drv_register(&pointer);
    auto* ta=lv_textarea_create(lv_scr_act());lv_obj_set_size(ta,300,100);
    auto* kb=lv_keyboard_create(lv_scr_act());PinKeypad::configure(kb);lv_keyboard_set_textarea(kb,ta);lv_obj_update_layout(kb);advance(20);
    for(uint16_t i=0;i<10;++i){char digit[2]={char('0'+i),0};assert(lv_btnmatrix_has_btn_ctrl(kb,button(kb,digit),LV_BTNMATRIX_CTRL_NO_REPEAT));}
    assert(!lv_btnmatrix_has_btn_ctrl(kb,button(kb,LV_SYMBOL_BACKSPACE),LV_BTNMATRIX_CTRL_NO_REPEAT));
    contact(kb,"5",true);advance(15);assert(strlen(lv_textarea_get_text(ta))==1); // prompt insertion
    advance(1500);assert(strlen(lv_textarea_get_text(ta))==1); // hold plus many missing IRQs
    contact(kb,"5",false);advance(15);contact(kb,"5",true);advance(15);assert(strlen(lv_textarea_get_text(ta))==2);
    contact(kb,"5",false);advance(15);
    for(unsigned i=0;i<10;++i){contact(kb,"5",true);advance(15);contact(kb,"5",false);advance(15);}
    assert(strlen(lv_textarea_get_text(ta))==12);
    contact(kb,LV_SYMBOL_BACKSPACE,true);advance(1000);assert(strlen(lv_textarea_get_text(ta))<10);
    contact(kb,LV_SYMBOL_BACKSPACE,false);advance(15);
    // Ordinary numeric keyboards retain long-press repeat.
    lv_obj_del(kb);lv_textarea_set_text(ta,"");kb=lv_keyboard_create(lv_scr_act());lv_keyboard_set_mode(kb,LV_KEYBOARD_MODE_NUMBER);lv_keyboard_set_textarea(kb,ta);lv_obj_update_layout(kb);
    contact(kb,"5",true);advance(1000);assert(strlen(lv_textarea_get_text(ta))>1);
    contact(kb,"5",false);advance(15);

    lv_obj_del(kb);
    lv_textarea_set_text(ta,"");
    lv_textarea_set_password_mode(ta,true);
    lv_textarea_set_password_show_time(ta,0);
    kb=lv_keyboard_create(lv_scr_act());
    WiFiKeyboard::configure(kb);
    lv_keyboard_set_textarea(kb,ta);
    lv_obj_update_layout(kb);
    auto enter=[&](const char* key,unsigned duration=20) {
        contact(kb,key,true);advance(duration);
        contact(kb,key,false);advance(20);
    };
    auto expect=[&](const char* value) {assert(!strcmp(lv_textarea_get_text(ta),value));};
    enter("a",1500);expect("a");
    enter("a");enter("a");expect("aaa"); // distinct fast taps
    contact(kb,"s",true);advance(30);
    contact(kb,"d",true);advance(40);
    contact(kb,"s",true);advance(30);
    contact(kb,"s",false);advance(20);expect("aaas"); // slide across a key boundary
    enter("ABC");enter("Q",1100);expect("aaasQ");
    enter("1#");enter("2",1100);enter("!",1100);enter(" ",1100);expect("aaasQ2! ");
    enter("abc");enter("z",1100);expect("aaasQ2! z");
    enter(LV_SYMBOL_BACKSPACE,900);assert(strlen(lv_textarea_get_text(ta))<8);
    std::cout<<"PASS: LVGL + touch driver, PIN and WiFi held keys, slides, rapid taps, mode switches, backspace repeat and unchanged ordinary keyboard\n";
}

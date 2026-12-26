#pragma once
#include "bus.h"
#include "profile.h"
#include "phone_packet.h"

namespace cdg {
// Recognize only PD300 application traffic. CH582 bootloader registers are
// deliberately absent. A valid selection or phone frame owns the receiver.
enum class Command { Invalid, Select, Phone, Settings };
inline Command decode(const Message &m) {
    const auto *p=m.data;
    if(m.reg==0xa3 && m.len==12 && (p[0]==0 || p[0]==1 || p[0]==3 || p[0]==BMS_ANT) &&
       la::be(p+10)==la::crc(p,10))return Command::Select;
    if(m.reg==0xa6 && phone::valid(p,m.len))return Command::Phone;
    if(m.reg==0xa7 && (m.len==LA_SHORT || m.len==LA_CMD) && p[0]==3 &&
       p[14]<LA_PAGES && m.len==(p[15]==LA_READ?LA_SHORT:LA_CMD) &&
       la::be(p+m.len-2)==la::crc(p,m.len-2))return Command::Settings;
    return Command::Invalid;
}
struct Stats {
    unsigned select=0, phone=0, settings=0, invalid=0;
    uint32_t received=0;
    bool owned=false;
    Command accept(const Message &m,uint32_t now){
        const auto op=decode(m);
        switch(op){
        case Command::Select: ++select;break;
        case Command::Phone: ++phone;break;
        case Command::Settings:
            if(owned){++settings;return op;}
            break;
        default:break;
        }
        if(op!=Command::Select && op!=Command::Phone){
            ++invalid;return Command::Invalid;
        }
        owned=true;received=now;
        return op;
    }
};
}

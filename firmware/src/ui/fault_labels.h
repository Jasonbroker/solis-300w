#pragma once
#include "../solis.h"
#include "incidents.h"
const char *incident_name(const incident *s,const char **code);
const char *incident_help(const incident *s);
static const char *event_label(unsigned i){
    const char *names[]={
        solis_tr("OUT 快速过压","OUT 快速過壓","OUT fast OVP"),
        solis_tr("OUT 慢速过压","OUT 慢速過壓","OUT slow OVP"),
        solis_tr("OUT 短路","OUT 短路","OUT short circuit"),
        solis_tr("OUT 过载","OUT 過載","OUT overload"),
        solis_tr("OUT NTC 高温","OUT NTC 高溫","OUT NTC hot"),
        solis_tr("OUT 芯片高温","OUT 晶片高溫","OUT chip hot"),
        solis_tr("OUT 电池过压","OUT 電池過壓","OUT battery OVP"),
        solis_tr("IN 快速过压","IN 快速過壓","IN fast OVP"),
        solis_tr("IN 慢速过压","IN 慢速過壓","IN slow OVP"),
        solis_tr("IN NTC 高温","IN NTC 高溫","IN NTC hot"),
        solis_tr("IN 芯片高温","IN 晶片高溫","IN chip hot"),
        solis_tr("IN 电池过压","IN 電池過壓","IN battery OVP"),
        NULL,
        solis_tr("IN 充电超时","IN 充電超時","IN timeout"),
        solis_tr("电池低于 1.5V","電池低於 1.5V","Battery <1.5V"),
        solis_tr("CC 过压","CC 過壓","CC overvoltage"),
        solis_tr("D+ / D- 过压","D+ / D- 過壓","D+ / D- overvoltage"),
        solis_tr("IN 高温 62368","IN 高溫 62368","IN hot 62368"),
        solis_tr("IN 低温 62368","IN 低溫 62368","IN cold 62368"),
        solis_tr("OUT 低温 62368","OUT 低溫 62368","OUT cold 62368")};
    return names[i];
}

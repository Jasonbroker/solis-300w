#include "esp_rom_gpio.h"
#include "soc/gpio_sig_map.h"
// Isolated C3, USB power only. Use GPIO matrix open drain outputs as an
// independent, slow I2C master on the real pads. Never compiled for use
// in a PD300. No jumper, external pulls, charger or BMS required.
#include "bus.h"
#include "phone_time.h"
#include "driver/gpio.h"
#include "esp_rom_sys.h"
#include <stdio.h>
#include <string.h>
enum {D=6,C=7};
static void bit(int pin,int high){
    int signal=pin==C?I2CEXT0_SCL_OUT_IDX:I2CEXT0_SDA_OUT_IDX;
    esp_rom_gpio_connect_out_signal(pin,high?signal:SIG_GPIO_OUT_IDX,false,false);
    esp_rom_delay_us(3);
}
static int clock_bit(int v){
    bit(D,v);bit(C,1);
    for(int i=0;i<80 && !gpio_get_level(C);i++)esp_rom_delay_us(1);
    int b=gpio_get_level(D);bit(C,0);return b;
}
static void start(void){bit(D,1);bit(C,1);bit(D,0);bit(C,0);}
static void stop(void){bit(D,0);bit(C,1);bit(D,1);}
static int send_byte(uint8_t v){
    for(int i=7;i>=0;i--)clock_bit(v&(1<<i));
    return !clock_bit(1);
}
static int read_page(uint8_t reg,unsigned n){
    uint8_t src[50],result[50];
    for(unsigned i=0;i<n;i++)src[i]=(uint8_t)(reg+7*i);
    bus_publish(reg,src);
    start();
    int ack=send_byte(0x58);ack+=2*send_byte(reg);
    start();ack+=4*send_byte(0x59);
    for(unsigned i=0;i<n;i++){
        unsigned v=0;
        for(int j=0;j<8;j++)v=2*v+clock_bit(1);
        result[i]=v;clock_bit(i+1==n);
    }
    stop();
    unsigned i=0;
    while(i<n && result[i]==src[i])i++;
    printf("read %02x ACK=%d match=%u/%u first=%02x last=%02x\n",reg,ack,i,n,result[0],result[n-1]);
    return ack==7 && i==n;
}
static int write_page(uint8_t reg,int n){
    start();
    int ack=send_byte(0x58);
    ack+=send_byte(reg);
    for(int i=0;i<n;i++)ack+=send_byte(i+1);
    stop();
    Message m={0};
    int ok=bus_pop(&m) && m.reg==reg && m.len==n;
    for(int i=0;i<n;i++)if(m.data[i]!=i+1)ok=0;
    printf("write %02x ACK=%d bytes=%d/%d ok=%d\n",reg,ack,m.len,n,ok);
    return ack==n+2 && ok;
}
void loopback(void){
    gpio_set_level(C,0);gpio_set_level(D,0);
    gpio_set_pull_mode(C,GPIO_PULLDOWN_ONLY);esp_rom_delay_us(20);
    int pulled=gpio_get_level(C);
    gpio_set_pull_mode(C,GPIO_PULLUP_ONLY);
    if(pulled){bit(C,1);puts("external clock pull, skipped");return;}
    bit(C,0);gpio_set_pull_mode(D,GPIO_PULLDOWN_ONLY);esp_rom_delay_us(20);
    pulled=gpio_get_level(D);
    gpio_set_pull_mode(D,GPIO_PULLUP_ONLY);
    if(pulled){stop();puts("external data pull, skipped");return;}
    stop();
    int ok=write_page(0xa3,12);
    ok+=read_page(0xa1,49);
    ok+=read_page(0xa2,50);
    ok+=write_page(0xa6,40);
    ok+=write_page(0xa6,76);
    ok+=write_page(0xa7,30);
    ok+=write_page(0xa7,42);
    ok+=read_page(0xa8,50);
    ok+=read_page(PHONE_TIME_REG,PHONE_TIME_SIZE);
    Counts c=bus_counts();
    printf("loopback %d/9 reads=%u writes=%u drops=%u\n",ok,c.reads,c.writes,c.drops);
}

// macOS/Linux. clang -Wall -O2 usb_iap.c $(pkg-config --cflags --libs libusb-1.0) -o usb_iap
// No disk access. A successful transfer acknowledges the request, not a flash.
#include <libusb.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static int open_board(libusb_device *dev,libusb_device_handle **out,char serial[64]){
    struct libusb_device_descriptor d;
    if(libusb_get_device_descriptor(dev,&d) || d.idVendor!=0x2e3c ||
       d.idProduct!=0x5760 || (d.bcdDevice!=0x0300 && d.bcdDevice!=0x0301 && d.bcdDevice!=0x0303))return 0;
    struct libusb_config_descriptor *cfg;
    if(libusb_get_active_config_descriptor(dev,&cfg))return 0;
    int protocol=d.bcdDevice==0x0303 ? 4 : d.bcdDevice==0x0301 ? 2 : 1;
    int ok=cfg->bNumInterfaces==1 && cfg->interface[0].num_altsetting==1;
    if(ok){
        const struct libusb_interface_descriptor *i=cfg->interface[0].altsetting;
        ok=i->bInterfaceNumber==0 && i->bNumEndpoints==0 && i->bInterfaceClass==0xff &&
           i->bInterfaceSubClass==0x53 && i->bInterfaceProtocol==protocol;
    }
    libusb_free_config_descriptor(cfg);
    if(!ok)return 0;
    libusb_device_handle *h;
    int result=libusb_open(dev,&h);
    if(result){fprintf(stderr,"USB: %s\n",libusb_error_name(result));return 0;}
    unsigned char name[64];
    const char *product=protocol==4?"Solis BL2":"Solis 3 USB";
    if(libusb_get_string_descriptor_ascii(h,d.iProduct,name,sizeof name)!=(int)strlen(product) ||
       strcmp((char*)name,product) ||
       libusb_get_string_descriptor_ascii(h,d.iSerialNumber,(unsigned char*)serial,64)!=12){
        libusb_close(h);
        return 0;
    }
    *out=h;
    return protocol;
}
int main(int argc,char **argv){
    int enter=argc==3 && !strcmp(argv[1],"--enter") && strlen(argv[2])==12;
    int hold=argc==4 && !strcmp(argv[1],"--awake") && strlen(argv[2])==12;
    int restore=argc==3 && !strcmp(argv[1],"--restore") && strlen(argv[2])==12;
    char *end=NULL;
    long minutes=hold ? strtol(argv[3],&end,10) : 0;
    if((hold && (*end || minutes<1 || minutes>60)) ||
       (!enter && !hold && !restore && !(argc==2 && !strcmp(argv[1],"--status")))){
        fprintf(stderr,"Usage: %s --status | --enter SERIAL | --awake SERIAL MINUTES (1-60) | --restore SERIAL\n",argv[0]);return 2;
    }
    libusb_device **devices;
    if(libusb_init(NULL))return 1;
    ssize_t count=libusb_get_device_list(NULL,&devices);
    if(count<0){libusb_exit(NULL);return 1;}
    libusb_device_handle *board=NULL;
    int code=1,protocol=0;
    for(ssize_t i=0;i<count;i++){
        char serial[64]={0};
        libusb_device_handle *h;
        int found=open_board(devices[i],&h,serial);
        if(!found)continue;
        printf("%s  %s\n",found==4?"Solis BL2":"Solis 3 USB",serial);
        if((enter || hold || restore) && strcmp(argv[2],serial)){libusb_close(h);continue;}
        if(board){
            libusb_close(h);
            fprintf(stderr,"Ambiguous USB target.\n");goto done;
        }
        board=h;
        protocol=found;
    }
    if(!board){fprintf(stderr,"No matching Solis 3 USB device.\n");goto done;}
    if(protocol==4){
        if(enter || hold || restore){fprintf(stderr,"P01 is read-only.\n");goto done;}
        uint8_t p[16];
        int n=libusb_control_transfer(board,0xc0,0x63,0x3244,0,p,sizeof p,1500);
        if(n!=sizeof p || memcmp(p,"SP01",4)){fprintf(stderr,"Invalid P01 reply.\n");goto done;}
        printf("BL2 P01  stage=%u auth=%u code=%u spi=%u JEDEC=%02X%02X%02X %uMiB journal=%u A=%u\n",
               p[4],p[5],p[13],p[6],p[10],p[11],p[12],p[9],p[7],p[8]);
        code=0;
        goto done;
    }
    if(protocol==2 && enter){
        fprintf(stderr,"Use loader/enter.py or loader/send.py for Next BL.\n");
        goto done;
    }
    uint8_t reply[12];
    int n=libusb_control_transfer(board,0xc0,0x51,0x534c,0,reply,sizeof reply,1500);
    if(n!=sizeof reply || memcmp(reply,"SOLIS3",6) ||
       (protocol==1 ? reply[6]!=1 : (reply[6]!=2 && reply[6]!=3))){
        fprintf(stderr,"Invalid USB reply (%d).\n",n);goto done;
    }
    if(protocol==2)printf("Next BL slot %c\n",reply[6]==2?'A':'B');
    if(reply[10]==1)printf("Temporary awake: %u min\n",reply[11]);
    if(hold || restore){
        if(reply[10]!=1){fprintf(stderr,"No awake support on this firmware.\n");goto done;}
        n=libusb_control_transfer(board,0x40,0x53,0x4157,(uint16_t)minutes,NULL,0,1500);
        if(n){fprintf(stderr,"Timer request not confirmed (%d).\n",n);goto done;}
        puts(hold?"Temporary awake requested.":"Normal sleep requested.");
        code=0;
        goto done;
    }
    unsigned token=reply[8] | (reply[9]<<8);
    if(reply[7]!=1 || !token){fprintf(stderr,"Busy. Show home and disconnect loads.\n");goto done;}
    puts("Ready");
    if(enter){
        n=libusb_control_transfer(board,0x40,0x52,0x4950,token,NULL,0,1500);
        if(n!=0){fprintf(stderr,"Request not confirmed (%d).\n",n);goto done;}
        puts("Request sent. Check for LBDZ 300W / Ready.TXT after countdown.");
    }
    code=0;
done:
    if(board)libusb_close(board);
    libusb_free_device_list(devices,1);
    libusb_exit(NULL);
    return code;
}

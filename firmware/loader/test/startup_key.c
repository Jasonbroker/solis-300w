#include "startup_key.h"
#include <assert.h>
int main(void){
    boot_key k={0};
    assert(key_step(&k,1649,false,false,false)==ANIMATING);
    assert(key_step(&k,1650,false,false,false)==START_APP);
    // A software request enters the waiting page without an initial hold.
    assert(key_step(&k,2200,false,true,false)==ANIMATING);
    assert(key_step(&k,602200,true,true,false)==ANIMATING);
    assert(key_step(&k,602225,true,true,false)==ANIMATING);
    assert(key_step(&k,602300,false,true,false)==ANIMATING);
    assert(key_step(&k,602325,false,true,false)==EXIT_USB);
    k=(boot_key){0};
    assert(key_step(&k,0,true,false,false)==ANIMATING);
    assert(key_step(&k,25,true,false,false)==ANIMATING);
    assert(key_step(&k,999,false,false,false)==ANIMATING);
    assert(key_step(&k,1024,false,false,false)==ANIMATING);
    assert(key_step(&k,1650,false,false,false)==START_APP);
    k=(boot_key){0};
    assert(key_step(&k,1649,true,false,false)==ANIMATING);
    assert(key_step(&k,1700,true,false,false)==ANIMATING);
    assert(key_step(&k,2648,true,false,false)==ANIMATING);
    assert(key_step(&k,2649,true,false,false)==ENTER_USB);
    assert(key_step(&k,5100,true,true,false)==ANIMATING);
    assert(key_step(&k,5150,false,true,false)==ANIMATING);
    assert(key_step(&k,5180,false,true,false)==ANIMATING);
    for(unsigned i=0;i<2;i++){
        unsigned t=6000+200*i;
        bool locked=i==0;
        assert(key_step(&k,t,true,true,locked)==ANIMATING);
        assert(key_step(&k,t+4,false,true,locked)==ANIMATING);
        assert(key_step(&k,t+8,true,true,locked)==ANIMATING);
        assert(key_step(&k,t+46,true,true,locked)==ANIMATING);
        assert(key_step(&k,t+70,false,true,locked)==ANIMATING);
        assert(key_step(&k,t+100,false,true,false)==(locked?ANIMATING:EXIT_USB));
    }
}

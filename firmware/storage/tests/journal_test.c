#include "fake_nor.h"
static int boot(int next){
    journal_start(next);
    unsigned k=0;
    while(journal_state()==STORE_SCAN){assert(k++<1024);journal_scan();}
    return journal_state();
}
int main(void){
    uint8_t a[CURVE_TIMED],b[CURVE_TIMED],copy[CURVE_TIMED];
    memset(a,0x5a,sizeof a);memset(b,0x22,sizeof b);
    for(unsigned cap=8;cap<=16;cap+=8){
        g_spi_flash_size=cap<<20;memset(chip,255,g_spi_flash_size);
        writes=0;
        foreign_id=1;assert(boot(1)==STORE_IO);foreign_id=0;
        g_spi_flash_ready=0;assert(boot(0)==STORE_IO);g_spi_flash_ready=1;
        chip[4u<<20]=0;assert(boot(0)==STORE_OCCUPIED);assert(boot(1)==STORE_OCCUPIED);
        chip[4u<<20]=255;chip[start()-94]=42;assert(boot(0)==STORE_OCCUPIED);chip[start()-94]=255;
        chip[start()+64]=0;assert(boot(1)==STORE_OCCUPIED);chip[start()+64]=255;
        read_bad=1;assert(boot(1)==STORE_IO);assert(!writes);
        assert(boot(0)==STORE_READY);
        assert(!journal_append(TRIPS,b,SMALL_PAYLOAD+1));
        assert(!journal_append(TRACE0,b,TRACE_PAYLOAD+1));
        for(unsigned k=TRACE0;k<STREAMS;k++){
            a[0]=k;
            assert(journal_append(k,a,sizeof a));
            assert(journal_back(k,0,copy,sizeof a) && !memcmp(a,copy,sizeof a));
            for(unsigned cut=0;cut<=16;cut++){
                remaining=cut;
                assert(!journal_append(k,b,sizeof b));
                remaining=-1;
                assert(boot(1)==STORE_READY);
                assert(journal_back(k,0,copy,sizeof a) && !memcmp(a,copy,sizeof a));
            }
            assert(journal_append(k,b,sizeof b));
            erase_fail=1;assert(!journal_append(k,a,sizeof a));erase_fail=0;
            assert(boot(1)==STORE_READY);
            assert(journal_back(k,0,copy,sizeof b) && !memcmp(b,copy,sizeof b));
        }
        uint32_t val[FLOW_BYTES/4]={0};
        for(unsigned v=1;v<=FLOW_SLOTS*3;v++){
            val[0]=v;
            assert(journal_append(FLOWS,val,sizeof val));
            if(v%5==0)assert(journal_append(TRIPS,val,TRIP_BYTES));
        }
        assert(boot(0)==STORE_READY);
        for(unsigned back=0;back<FLOW_SLOTS;back++)
            assert(journal_back(FLOWS,back,val,sizeof val) && val[0]==FLOW_SLOTS*3-back);
        remaining=1;assert(!journal_append(FLOWS,a,SMALL_PAYLOAD));remaining=-1;
        assert(boot(1)==STORE_READY);
        assert(journal_back(FLOWS,0,val,sizeof val) && val[0]==FLOW_SLOTS*3);
        assert(journal_append(FLOWS,b,SMALL_PAYLOAD));
        assert(journal_back(FLOWS,0,copy,SMALL_PAYLOAD) && !memcmp(b,copy,SMALL_PAYLOAD));
        chip[start()+32]^=1;
        assert(boot(1)==STORE_READY);
        assert(journal_back(FLOWS,0,val,sizeof val) && val[0]==FLOW_SLOTS*3);
        for(unsigned i=0;i<4*SEGMENT;i++)assert(chip[g_spi_flash_size-1-i]==255);
        writes=0;foreign_id=1;
        assert(!journal_append(FLOWS,b,SMALL_PAYLOAD) && !writes);
        foreign_id=0;
        printf("%u MiB: protected bounds, CRC fallback, 4 x 17 cuts, erase failures and ring wrap OK\n",cap);
    }
}

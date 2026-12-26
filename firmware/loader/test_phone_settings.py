"""Linked Cortex-M4 code. Mock flash and SW6306 buses, no physical writes."""
import binascii
import hashlib
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives.serialization import Encoding, PublicFormat
from test_panel import word

def exercise(u,s,call,bus,writes):
    data=0x2005b000
    private=Ed25519PrivateKey.from_private_bytes(bytes(range(32)))
    public=private.public_key().public_bytes(Encoding.Raw,PublicFormat.Raw)
    seq=0
    def request(op,port,values=bytes(7),previous=None,bad=False):
        nonlocal seq
        seq+=1
        body=bytes([op,seq,port])+bytes(values)
        signature=public+bytes(32) if op==2 else bytes(64)
        if previous:
            signature=private.sign(body+previous[:18])
            if bad:signature=signature[::-1]
        body+=signature
        return body+binascii.crc_hqx(body,0).to_bytes(2,'big')
    def exchange(packet,error=0,accept=False):
        p=packet[2]
        u.mem_write(data,packet)
        assert not call('phone_offer',data,data+100)
        call('phone_settings_gui')
        if accept:
            assert not call('phone_bound')
            assert call('phone_pending',data+124)
            assert word(u,data+124)==int.from_bytes(hashlib.sha512(public).digest()[:4],'big')%100000000
            call('phone_accept')
        call('phone_port_poll',p)
        call('phone_settings_gui')
        assert call('phone_offer',data,data+100)
        reply=bytes(u.mem_read(data+100,20))
        assert reply[:3]==b'SC'+packet[1:2] and reply[3]>>6==p
        assert (reply[3]&31)==error,(packet[:10],reply,error)
        assert not binascii.crc_hqx(reply,0)
        count=len(writes)
        assert call('phone_offer',data,data+100)
        call('phone_settings_gui')
        call('phone_port_poll',p)
        assert count==len(writes)
        return reply
    call('bt_share',1)
    assert not exchange(request(1,0))[3]&32
    exchange(request(3,0),2)
    exchange(request(2,0),accept=True)
    assert call('phone_bound')
    exchange(request(2,0),1)
    call('limits_load')
    assert call('phone_bound')
    for i in range(3):
        state=exchange(request(1,i))
        assert state[3]&32 and state[4:10]==bytes([100,100,0,0,90,90])
        values=[45,65,20,40,30,50,state[10]]
        exchange(request(3,i,values,state,True),1)
        state=exchange(request(1,i))
        new=exchange(request(3,i,values,state))
        assert new[4:11]==bytes(values)
        assert bus[i][0x45]==45 and bus[i][0x4f]==65
        exchange(request(3,i,values,state),1)
        state=exchange(request(1,i))
        exchange(request(3,i,[101]+values[1:],state),5)
        state=exchange(request(1,i))
        values[6]^=1
        if i==2:
            exchange(request(3,i,values,state),5)
            state=exchange(request(1,i))
            u.mem_write(s['g_dc_output_on'],bytes([1]))
            exchange(request(3,i,values,state),4)
            u.mem_write(s['g_dc_output_on'],bytes([0]))
        else:
            state=exchange(request(3,i,values,state))
            assert state[10]==values[6]
            assert not bus[i][0x2b]&4 and not bus[i][0x2c]&128
            values[6]^=1
            state=exchange(request(3,i,values,state))
            assert bus[i][0x2b]&4 and bus[i][0x2c]&128
        for bit in (32,0):
            state=exchange(request(1,i))
            values[6]=bit
            assert exchange(request(3,i,values,state))[10]==bit
    call('phone_revoke')
    call('limits_load')
    assert not call('phone_bound')
    print('Phone binding, signatures, replay, limits, protocols, DC exclusion, revocation OK')
if __name__=='__main__':
    from test_channel_limits import check
    check(None,'phone')

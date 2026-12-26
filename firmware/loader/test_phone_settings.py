"""Linked Cortex-M4 code. Mock flash and SW6306 buses, no physical writes."""
import binascii
import hashlib
import struct
import zlib
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives.serialization import Encoding, PublicFormat
from test_panel import word

def exercise(u,s,call,bus,writes,fail):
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
    phone=0x0839c000+124
    policy=phone+44
    def overrides(mask,on):
        payload=struct.pack('<IIII',0x31505253,mask,on,0)+bytes(24)
        return payload+struct.pack('<I',zlib.crc32(payload))
    # Phone binding must not erase a valid preview setting upon migration.
    preview=overrides(1<<4,0)
    u.mem_write(phone,preview+b'\xff'*44)
    call('limits_load')
    call('bt_share',1)
    assert not exchange(request(1,0))[3]&32
    exchange(request(3,0),2)
    # An open prompt expires if the user has already ended sharing.
    packet=request(2,0)
    u.mem_write(data,packet)
    assert not call('phone_offer',data,data+100)
    call('phone_settings_gui')
    assert call('phone_pending',data+124)
    call('bt_share',0)
    call('phone_accept')
    call('phone_settings_gui')
    assert not call('phone_bound') and call('phone_offer',data,data+100)
    assert u.mem_read(data+103,1)[0]&31==7
    call('bt_share',1)
    fail.append(phone)
    exchange(request(2,0),8,accept=True)
    assert not fail and not call('phone_bound') and call('phone_binding_unsaved')
    call('phone_revoke')
    assert not call('phone_binding_unsaved')
    exchange(request(2,0),accept=True)
    assert call('phone_bound')
    assert word(u,phone)==0x31435053 and u.mem_read(policy,44)==preview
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
    def edit(bit,error=0):
        state=exchange(request(1,0))
        new=list(state[4:11])
        new[6]^=bit
        return exchange(request(3,0,new,state),error)
    # No collateral change with a device attached. Auto-managed PPS
    # and the last disabled UFCS level must not be overwritten remotely.
    bus[0][0x1d]=1
    edit(4,12)
    bus[0][0x1d]=0
    bus[0][0x2d]=0x70
    edit(1,13)
    bus[0][0x2d]=0
    edit(16)
    edit(8,11)
    bus[0][0x35]=8
    edit(8)
    assert exchange(request(1,0))[10]==24
    edit(24)
    edit(16)
    assert exchange(request(1,0))[10]==16 and bus[0][0x34]&32
    edit(16)
    # Split output/input decisions cannot be represented by the phone.
    # Keep them intact, including across unrelated limits and protocol edits.
    ufcs,scp,high=1<<13,1<<10,1<<9
    mask=ufcs|1<<14|scp|1<<16|high
    u.mem_write(policy,overrides(mask,ufcs|scp))
    call('limits_load')
    assert call('phone_bound')
    assert exchange(request(1,0))[10]==3
    edit(1,10)
    edit(2,10)
    assert edit(4)[10]==7
    state=exchange(request(1,0))
    assert exchange(request(3,0,[44]+list(state[5:11]),state))[4]==44
    call('sys_config_flush_now')
    kept=overrides(mask,ufcs|scp|high)
    assert u.mem_read(policy,44)==kept
    call('limits_load')
    assert call('phone_bound') and exchange(request(1,0))[10]==7
    fail.append(phone)
    call('phone_revoke')
    assert not fail and not call('phone_bound') and call('phone_binding_unsaved')
    assert u.mem_read(policy,44)==kept
    call('phone_revoke')
    assert not call('phone_binding_unsaved')
    call('limits_load')
    assert not call('phone_bound') and u.mem_read(policy,44)==kept
    print('Phone binding, migration, limits, split settings, active/automatic guards, revocation OK')
if __name__=='__main__':
    from test_channel_limits import check
    for slot in (None,0,1):
        check(slot,'phone')

#include "host_api.h"
#include "corne_encoder_rpc.c"

static cormoran_rsr_Response call(cormoran_rsr_Request req){
    zmk_custom_CallRequest raw={0};pb_callback_t cb={0};
    assert(sizeof(req)<=sizeof(raw.payload.bytes));
    memcpy(raw.payload.bytes,&req,sizeof(req));raw.payload.size=sizeof(req);
    assert(handle_encoder(&raw,&cb));return buffer_cormoran_rsr;
}
static cormoran_rsr_Response set(unsigned layer,unsigned sensor,unsigned id,unsigned code,unsigned tap,bool cw){
    cormoran_rsr_Request q={0};
    if(cw){
        q.which_request_type=cormoran_rsr_Request_set_layer_cw_binding_tag;
        q.request_type.set_layer_cw_binding=(cormoran_rsr_SetLayerCwBindingRequest){
            .sensor_index=sensor,.layer=layer,.has_binding=true,.binding={.behavior_id=id,.param1=code,.tap_ms=tap}};
    }else{
        q.which_request_type=cormoran_rsr_Request_set_layer_ccw_binding_tag;
        q.request_type.set_layer_ccw_binding=(cormoran_rsr_SetLayerCcwBindingRequest){
            .sensor_index=sensor,.layer=layer,.has_binding=true,.binding={.behavior_id=id,.param1=code,.tap_ms=tap}};
    }
    return call(q);
}
static void expect_binding(unsigned l,bool cw,const char *name,uint32_t code,unsigned tap){
    struct zmk_behavior_binding b={.behavior_dev="key_press",.param1=cw?stock_bindings[l].param1:stock_bindings[l].param2};
    uint32_t ms=5;
    corne_encoder_apply_override(&stock_bindings[l],l,0,cw,&b,&ms);
    assert(!strcmp(b.behavior_dev,name)&&b.param1==code&&ms==tap);
}
int main(void){
    cormoran_rsr_Response r=call((cormoran_rsr_Request){.which_request_type=cormoran_rsr_Request_get_sensors_tag});
    assert(r.response_type.get_sensors.sensors_count==1);
    r=call((cormoran_rsr_Request){.which_request_type=cormoran_rsr_Request_get_all_layer_bindings_tag});
    assert(r.response_type.get_all_layer_bindings.bindings_count==2);
    assert(r.response_type.get_all_layer_bindings.bindings[1].cw_binding.param1==0x107004f);
    expect_binding(0,true,"key_press",0xc00e9,5);
    r=set(0,0,101,0x70004,7,true);
    assert(r.response_type.set_layer_cw_binding.success&&save_count==1);
    assert(!strcmp(last_key,"corne_enc_v1/l00/d0")&&saved_len==8);
    expect_binding(0,true,"key_press",0x70004,7);
    expect_binding(0,false,"key_press",0xc00ea,5);
    expect_binding(1,true,"key_press",0x107004f,5);
    r=set(0,0,101,0x70004,7,true);assert(save_count==1);
    storage_rc=-EIO;r=set(0,0,101,0x70005,7,true);
    assert(r.which_response_type==cormoran_rsr_Response_error_tag);
    expect_binding(0,true,"key_press",0x70004,7);
    storage_rc=0;
    int writes=save_count;
    for(unsigned i=0;i<5;i++){
        switch(i){
        case 0:r=set(0,0,0x10065,0x70004,5,true);break;
        case 1:r=set(0,0,101,0x70004,21,true);break;
        case 2:r=set(3,0,101,0x70004,5,true);break;
        case 3:r=set(0,1,101,0x70004,5,true);break;
        default:r=set(2,0,101,0x70004,5,true);break;
        }
        assert(r.which_response_type==cormoran_rsr_Response_error_tag&&save_count==writes);
    }
    locked=1;r=set(0,0,101,0x70005,5,true);
    assert(r.which_response_type==cormoran_rsr_Response_error_tag&&save_count==writes);locked=0;
    r=set(0,0,102,0,5,false);assert(r.response_type.set_layer_ccw_binding.success);
    expect_binding(0,false,"none",0,5);
    r=set(0,0,101,0xc00e9,5,true);assert(r.response_type.set_layer_cw_binding.success);
    expect_binding(0,true,"key_press",0xc00e9,5);
    struct corne_encoder_record loaded={.mode=CORNE_ENC_KP,.keycode=0x70006,.tap_ms=6};
    assert(!load_record("l01/d1",8,read_fixture,&loaded));
    expect_binding(1,false,"key_press",0x70006,6);
    loaded.reserved=1;assert(!load_record("l01/d1",8,read_fixture,&loaded));
    expect_binding(1,false,"key_press",0x1070050,5);
    assert(load_record("l",8,read_fixture,&loaded)==-ENOENT);
    assert(load_record("l00/d1x",8,read_fixture,&loaded)==-ENOENT);
    assert(load_record("l99/d0",8,read_fixture,&loaded)==-ENOENT);
    r=set(0,0,0,0,0,false);assert(r.response_type.set_layer_ccw_binding.success);
    expect_binding(0,false,"key_press",0xc00ea,5);
    puts("PASS: real encoder adapter: original defaults, direction/layer isolation, validation, save failure, reload, restore and lock");
    return 0;
}

#!/usr/bin/env python3
"""Exercise the actual message server, envelope and worker RX admission."""
from test_v24_host import WIRE_STUB,H,RGB,VALID,WIRE,MSG,SERVER_STUB,src,compile_run
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
server=src('dya/v21/v22/message_server.inc')
adapter=r"""
#define CORNE_STYLE_COUNT 13
#define K_MSGQ_DEFINE(name,size,count,align) static int name
#define K_THREAD_DEFINE(...)
#define K_NO_WAIT 0
#define K_FOREVER -1
#define BT_GATT_WRITE_FLAG_CMD 2
#define BT_GATT_CCC_NOTIFY 1
static bool subscribed=true,queue_full;
static int queued,refs,persisted;
static uint8_t queued_message[20];
static int32_t rgb_state[7],style_state[13],policy_state[3],flash_state[7][7];
static struct bt_conn *bt_conn_ref(struct bt_conn *c){refs++;return c;}
static void bt_conn_unref(struct bt_conn *c){refs--;}
static bool bt_gatt_is_subscribed(struct bt_conn *c,const struct bt_gatt_attr *a,int mode){return subscribed;}
bool corne_activity_note_remote(void){return allowed;}
static int peer_values(unsigned page,int32_t *v){v[0]=page;v[1]=22;v[2]=33;v[3]=44;return 0;}
int corne_rgb_message_apply(const int32_t *v){if(result_error)return result_error;memcpy(rgb_state,v,sizeof rgb_state);persisted++;return 0;}
int corne_v21_rgb_get(int32_t *v){memcpy(v,rgb_state,sizeof rgb_state);return 0;}
static int32_t col_values[3];
int corne_columns_reset(void){memset(col_values,0,sizeof(col_values));return 0;}
int corne_columns_set(unsigned key,const int32_t *v){(void)key;memcpy(col_values,v,sizeof(col_values));return 0;}
int corne_columns_get(unsigned key,int32_t *v){(void)key;memcpy(v,col_values,sizeof(col_values));return 0;}
static int32_t flash_default[7]={0x123456,10,20,30,40,2,1};
int corne_flash_message_apply(unsigned i,const int32_t *v,bool reset){
 if(result_error)return result_error;
 memcpy(flash_state[i],reset?flash_default:v,7*sizeof(int32_t));persisted++;return 0;
}
int corne_flash_get(unsigned i,bool defaults,int32_t *v){memcpy(v,defaults?flash_default:flash_state[i],7*sizeof(int32_t));return 0;}
int corne_style_reset(void){memset(style_state,0,sizeof style_state);persisted++;return result_error;}
int corne_style_set(unsigned i,int32_t v){if(result_error)return result_error;style_state[i]=v;persisted++;return 0;}
int corne_style_get(bool defaults,int32_t *v){if(defaults)memset(v,0,sizeof style_state);else memcpy(v,style_state,sizeof style_state);return 0;}
int corne_widget_policy_set(const int32_t *v){if(result_error)return result_error;memcpy(policy_state,v,sizeof policy_state);persisted++;return 0;}
int corne_widget_policy_get(unsigned view,int32_t *v){memcpy(v,policy_state,sizeof policy_state);return 0;}
static int k_msgq_put(int *q,const void *job,int timeout);
static int k_msgq_get(int *q,void *job,int timeout){return -EAGAIN;}
void corne_message_send_reply(struct bt_conn *c,const uint8_t *p){}
"""
tests=r"""
static int k_msgq_put(int *q,const void *data,int timeout){
 if(queue_full)return -EAGAIN;
 const struct corne_msg_job *job=data;memcpy(queued_message,job->data,20);queued++;return 0;
}
int main(void){
 uint8_t packet[20],req[20],reply[20];int32_t result[4],actual[4];
 struct corne_control_record record;
 struct bt_conn c={1,1,2};struct bt_gatt_attr a;
 int32_t rgb[]={1,36,360,100,100,5,100};
 assert(!corne_control_encode(packet,CORNE_CONTROL_RGB,0,rgb,0));
 assert(!corne_msg_request(req,packet,0,42)&&!corne_msg_decode(req,&record));
 assert(!memcmp(record.v,rgb,sizeof rgb));
 c.security=1;assert(corne_message_receive(&c,&a,req,20,0,2)==-3&&!queued);c.security=2;
 assert(corne_message_receive(&c,&a,req,20,0,0)==-3&&!queued);
 assert(corne_message_receive(&c,&a,req,20,1,2)==-7&&!queued);
 assert(corne_message_receive(&c,&a,req,19,0,2)==-13&&!queued);
 subscribed=false;assert(corne_message_receive(&c,&a,req,20,0,2)==-3&&!queued);subscribed=true;
 queue_full=true;assert(corne_message_receive(&c,&a,req,20,0,2)==-0x80&&!refs&&!queued);queue_full=false;
 assert(corne_message_receive(&c,&a,req,20,0,2)==20&&queued==1&&refs==1&&!persisted);
 assert(!corne_message_apply(queued_message,result)&&persisted==1&&!memcmp(rgb_state,rgb,sizeof rgb));
 bt_conn_unref(&c);assert(!refs);
 assert(corne_msg_matches_write(packet,result));
 corne_msg_response(reply,42,0,result);assert(!corne_msg_reply(reply,42,actual)&&!memcmp(actual,result,sizeof result));
 assert(corne_msg_reply(reply,43,actual)==-EINVAL);
 result_error=-EIO;assert(corne_message_apply(req,result)==-EIO&&persisted==1);result_error=0;
 reset_busy=true;assert(corne_message_apply(req,result)==-EBUSY);reset_busy=false;
 /* Read, including compact new pages: no mutation. */
 assert(!corne_msg_request(req,NULL,74,43)&&!corne_message_apply(req,result)&&result[0]==74&&persisted==1);
 assert(corne_msg_request(req,NULL,59,43)==-ERANGE);
 assert(!corne_control_encode(packet,CORNE_CONTROL_RESET,0,NULL,10));
 assert(corne_msg_request(req,packet,0,44)==-EINVAL);
 int32_t flash[]={0xabcdef,10,20,30,40,2,1};
 assert(!corne_control_encode(packet,CORNE_CONTROL_FLASH,2,flash,0));
 assert(!corne_msg_request(req,packet,0,45)&&!corne_message_apply(req,result)&&corne_msg_matches_write(packet,result));
 assert(!memcmp(flash_state[2],flash,sizeof flash));
 assert(!corne_control_encode(packet,CORNE_CONTROL_FLASH_RESET,2,NULL,0));
 assert(!corne_msg_request(req,packet,0,46)&&!corne_message_apply(req,result)&&!memcmp(flash_state[2],flash_default,sizeof flash_default));
 int32_t color=0x121234;
 assert(!corne_control_encode(packet,CORNE_CONTROL_STYLE,3,&color,0));
 assert(!corne_msg_request(req,packet,0,47)&&!corne_message_apply(req,result)&&corne_msg_matches_write(packet,result)&&style_state[3]==color);
 int32_t policy[]={1,10,1};
 assert(!corne_control_encode(packet,CORNE_CONTROL_POLICY,0,policy,0));
 assert(!corne_msg_request(req,packet,0,48)&&!corne_message_apply(req,result)&&corne_msg_matches_write(packet,result));
 corne_msg_response(reply,48,-116,NULL);assert(corne_msg_reply(reply,48,actual)==-116);
 req[3]=1;assert(corne_message_apply(req,result)==-EINVAL);
 puts("V27 message server: encrypted command admission, RX-only enqueue, persistence-confirmed reply, reads, all settings kinds, invalid/reset/timeout guards");
}
"""
compile_run("message-server",WIRE_STUB+H+RGB+VALID+WIRE+MSG+SERVER_STUB+adapter+server+tests)

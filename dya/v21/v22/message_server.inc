/* Right: execute one complete command in a dedicated preemptible thread.
 * The BT RX callback only copies an encrypted 20-byte message. */
extern int corne_rgb_message_apply(const int32_t *v);
extern int corne_flash_message_apply(unsigned i,const int32_t *v,bool reset);
extern bool corne_activity_remote_allowed(void);
extern bool corne_activity_note_remote(void);
struct corne_msg_job {struct bt_conn *conn;uint8_t data[20];};
K_MSGQ_DEFINE(corne_msg_jobs,sizeof(struct corne_msg_job),2,4);

static int corne_message_apply(const uint8_t *p,int32_t *out){
    struct corne_control_record r;
    int rc=corne_msg_decode(p,&r);if(rc)return rc;
    if(p[1]==CORNE_MSG_READ)return peer_values(p[2],out);
    if(corne_recovery_pending()||!corne_activity_remote_allowed()||!corne_activity_note_remote())return -EBUSY;
    int32_t actual[CORNE_STYLE_COUNT]={0};uint8_t canonical[20];
    switch(r.kind){
    case CORNE_CONTROL_COLUMNS:
        rc=r.profile==255?corne_columns_reset():corne_columns_set(r.profile,r.v);
        if(!rc&&r.profile!=255)rc=corne_columns_get(r.profile,actual);
        if(!rc&&memcmp(actual,r.v,3*sizeof(int32_t)))rc=-EAGAIN;
        if(!rc)rc=corne_control_encode(canonical,r.kind,r.profile,actual,0);
        break;
    case CORNE_CONTROL_RGB:
        rc=corne_rgb_message_apply(r.v);
        if(!rc)rc=corne_v21_rgb_get(actual);
        if(!rc&&memcmp(actual,r.v,7*sizeof(int32_t)))rc=-EAGAIN;
        if(!rc)rc=corne_control_encode(canonical,r.kind,0,actual,0);
        break;
    case CORNE_CONTROL_FLASH:
    case CORNE_CONTROL_FLASH_RESET:
        rc=corne_flash_message_apply(r.profile,r.v,r.kind==CORNE_CONTROL_FLASH_RESET);
        if(!rc)rc=corne_flash_get(r.profile,false,actual);
        if(!rc){
            if(r.kind==CORNE_CONTROL_FLASH_RESET)rc=corne_flash_get(r.profile,true,r.v);
            if(!rc&&memcmp(actual,r.v,7*sizeof(int32_t)))rc=-EAGAIN;
        }
        if(!rc)rc=corne_control_encode(canonical,CORNE_CONTROL_FLASH,r.profile,actual,0);
        break;
    case CORNE_CONTROL_STYLE:
        rc=r.profile==255?corne_style_reset():corne_style_set(r.profile,r.v[0]);
        if(!rc){
            corne_style_get(false,actual);
            if(r.profile==255){
                int32_t defaults[CORNE_STYLE_COUNT];corne_style_get(true,defaults);
                if(memcmp(defaults,actual,sizeof(defaults)))rc=-EAGAIN;
                actual[0]=0;
            }else{
                if(actual[r.profile]!=r.v[0])rc=-EAGAIN;
                actual[0]=actual[r.profile];
            }
        }
        if(!rc)rc=corne_control_encode(canonical,r.kind,r.profile,actual,0);
        break;
    case CORNE_CONTROL_POLICY:
        rc=corne_widget_policy_set(r.v);
        if(!rc)rc=corne_widget_policy_get(2,actual);
        if(!rc&&memcmp(actual,r.v,3*sizeof(int32_t)))rc=-EAGAIN;
        if(!rc)rc=corne_widget_policy_get(0,actual);
        if(!rc&&memcmp(actual,r.v,3*sizeof(int32_t)))rc=-EAGAIN;
        if(!rc)rc=corne_control_encode(canonical,r.kind,0,actual,0);
        break;
    default:return -ENOTSUP;
    }
    if(!rc)corne_msg_payload_words(canonical,out);
    return rc;
}
static bool corne_msg_conn_ok(struct bt_conn *conn){
    struct bt_conn_info info;
    return !bt_conn_get_info(conn,&info)&&info.role==BT_CONN_ROLE_PERIPHERAL&&
           info.state==BT_CONN_STATE_CONNECTED&&bt_conn_get_security(conn)>=BT_SECURITY_L2;
}
ssize_t corne_message_receive(struct bt_conn *conn,const struct bt_gatt_attr *attr,
                              const void *buf,uint16_t len,uint16_t offset,uint8_t flags);
ssize_t corne_message_receive(struct bt_conn *conn,const struct bt_gatt_attr *attr,
                                     const void *buf,uint16_t len,uint16_t offset,uint8_t flags){
    if(!corne_msg_conn_ok(conn)||flags!=BT_GATT_WRITE_FLAG_CMD)
        return BT_GATT_ERR(BT_ATT_ERR_WRITE_NOT_PERMITTED);
    if(offset)return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
    if(len!=20)return BT_GATT_ERR(BT_ATT_ERR_INVALID_ATTRIBUTE_LEN);
    const uint8_t *p=buf;
    if(p[0]!=CORNE_MSG_REQUEST||!sys_get_le16(p+18)||p[1]==CORNE_CONTROL_RESET)
        return BT_GATT_ERR(0x81);
    if(!bt_gatt_is_subscribed(conn,attr,BT_GATT_CCC_NOTIFY))
        return BT_GATT_ERR(BT_ATT_ERR_WRITE_NOT_PERMITTED);
    struct corne_msg_job job={.conn=bt_conn_ref(conn)};
    memcpy(job.data,p,sizeof(job.data));
    if(k_msgq_put(&corne_msg_jobs,&job,K_NO_WAIT)){
        bt_conn_unref(job.conn);return BT_GATT_ERR(0x80);
    }
    return len;
}
extern void corne_message_send_reply(struct bt_conn *conn,const uint8_t *response);
static void corne_message_worker(void *a,void *b,void *c){
    ARG_UNUSED(a);ARG_UNUSED(b);ARG_UNUSED(c);
    for(;;){
        struct corne_msg_job job;k_msgq_get(&corne_msg_jobs,&job,K_FOREVER);
        if(corne_msg_conn_ok(job.conn)){
            int32_t actual[4]={0};uint8_t response[20];
            int rc=corne_message_apply(job.data,actual);
            corne_msg_response(response,sys_get_le16(job.data+18),rc,actual);
            if(corne_msg_conn_ok(job.conn))corne_message_send_reply(job.conn,response);
        }
        bt_conn_unref(job.conn);
    }
}
K_THREAD_DEFINE(corne_message_worker_id,4096,corne_message_worker,NULL,NULL,NULL,9,0,0);

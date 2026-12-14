/* Included only on the central. No polling radio requests or auto reconnect. */
static struct k_spinlock msg_lock;
static struct bt_conn *msg_link,*msg_sub_link;
static uint16_t msg_handle,msg_seq,msg_waiting;
static bool msg_sub_ready;
static int msg_result;
static int32_t msg_values[4];
static struct bt_gatt_subscribe_params msg_sub;

void corne_msg_found(struct bt_conn *conn,uint16_t handle){
    k_spinlock_key_t key=k_spin_lock(&msg_lock);
    if(!msg_link){msg_link=bt_conn_ref(conn);msg_handle=handle;}
    else if(msg_link==conn)msg_handle=handle;
    k_spin_unlock(&msg_lock,key);
}
bool corne_msg_known(struct bt_conn *conn){
    k_spinlock_key_t key=k_spin_lock(&msg_lock);
    bool known=msg_link==conn&&msg_handle;
    k_spin_unlock(&msg_lock,key);return known;
}
void corne_msg_lost(struct bt_conn *conn){
    struct bt_conn *release=NULL;
    k_spinlock_key_t key=k_spin_lock(&msg_lock);
    if(msg_link==conn){
        release=msg_link;msg_link=NULL;msg_handle=0;msg_sub_ready=false;
        if(msg_waiting){msg_result=-ENOTCONN;msg_waiting=0;}
    }
    /* Subscription storage is released only by the stack's removal
     * notification, not by a local timeout or slot cleanup. */
    k_spin_unlock(&msg_lock,key);
    if(release)bt_conn_unref(release);
}
static uint8_t msg_notify(struct bt_conn *conn,struct bt_gatt_subscribe_params *params,
                          const void *data,uint16_t len){
    ARG_UNUSED(params);
    struct bt_conn *release=NULL;
    k_spinlock_key_t key=k_spin_lock(&msg_lock);
    if(!data){
        if(msg_sub_link&&(!conn||conn==msg_sub_link)){
            release=msg_sub_link;msg_sub_link=NULL;msg_sub_ready=false;
            if(msg_waiting){msg_waiting=0;msg_result=-ENOTCONN;}
        }
        k_spin_unlock(&msg_lock,key);if(release)bt_conn_unref(release);
        return BT_GATT_ITER_STOP;
    }
    const uint8_t *p=data;
    if(conn==msg_link&&conn==msg_sub_link&&msg_sub_ready&&msg_waiting&&len==20&&
       p[0]==CORNE_MSG_RESPONSE&&sys_get_le16(p+2)==msg_waiting){
        msg_result=corne_msg_reply(p,msg_waiting,msg_values);
        msg_waiting=0;
    }
    k_spin_unlock(&msg_lock,key);return BT_GATT_ITER_CONTINUE;
}
static void msg_subscribed(struct bt_conn *conn,uint8_t err,struct bt_gatt_subscribe_params *params){
    ARG_UNUSED(params);
    k_spinlock_key_t key=k_spin_lock(&msg_lock);
    if(conn==msg_sub_link&&conn==msg_link)msg_sub_ready=err==0;
    k_spin_unlock(&msg_lock,key);
}
static int msg_ensure_subscription(struct bt_conn *conn,uint16_t *handle){
    bool start=false;
    k_spinlock_key_t key=k_spin_lock(&msg_lock);
    if(conn!=msg_link||!msg_handle){k_spin_unlock(&msg_lock,key);return -EAGAIN;}
    *handle=msg_handle;
    if(msg_sub_link&&msg_sub_link!=conn){k_spin_unlock(&msg_lock,key);return -EBUSY;}
    if(!msg_sub_link){
        memset(&msg_sub,0,sizeof(msg_sub));
        msg_sub.notify=msg_notify;msg_sub.subscribe=msg_subscribed;
        msg_sub.value_handle=*handle;
        /* The new characteristic is declared immediately before its CCC.
         * The existing service attributes retain their original order. */
        msg_sub.ccc_handle=*handle+1;
        msg_sub.value=BT_GATT_CCC_NOTIFY;
#if IS_ENABLED(CONFIG_BT_SMP)
        msg_sub.min_security=BT_SECURITY_L2;
#endif
        atomic_set_bit(msg_sub.flags,BT_GATT_SUBSCRIBE_FLAG_VOLATILE);
        msg_sub_link=bt_conn_ref(conn);msg_sub_ready=false;start=true;
    }
    k_spin_unlock(&msg_lock,key);
    if(start){
        int rc=bt_gatt_subscribe(conn,&msg_sub);
        if(rc){
            struct bt_conn *release=NULL;
            key=k_spin_lock(&msg_lock);
            if(msg_sub_link==conn){release=msg_sub_link;msg_sub_link=NULL;msg_sub_ready=false;}
            k_spin_unlock(&msg_lock,key);if(release)bt_conn_unref(release);
            return rc;
        }
    }
    /* Once per connection, wait for actual CCC acknowledgement. Do not
     * recycle pending subscribe params on a timeout. */
    for(unsigned i=0;i<60;i++){
        key=k_spin_lock(&msg_lock);
        bool same=conn==msg_link&&conn==msg_sub_link,ready=msg_sub_ready;
        k_spin_unlock(&msg_lock,key);
        if(!same)return -ENOTCONN;
        if(ready)return 0;
        k_sleep(K_MSEC(50));
    }
    return -ETIMEDOUT;
}
static int corne_message_exchange(struct bt_conn *conn,const uint8_t *packet,unsigned page,int32_t *out){
    uint16_t handle=0;
    if(bt_conn_get_security(conn)<BT_SECURITY_L2)return -EACCES;
    if(bt_gatt_get_mtu(conn)<23)return -EMSGSIZE;
    int rc=msg_ensure_subscription(conn,&handle);if(rc)return rc;
    uint8_t request[20];
    k_spinlock_key_t key=k_spin_lock(&msg_lock);
    if(conn!=msg_link||!msg_sub_ready||msg_waiting){
        k_spin_unlock(&msg_lock,key);return -EBUSY;
    }
    if(++msg_seq==0)++msg_seq;
    uint16_t seq=msg_seq;
    rc=corne_msg_request(request,packet,page,seq);
    if(!rc){msg_waiting=seq;msg_result=-EINPROGRESS;}
    k_spin_unlock(&msg_lock,key);if(rc)return rc;
    /* The stack copies this 20-byte packet. Acceptance is NOT success:
     * only the matching application notification completes the command. */
    rc=bt_gatt_write_without_response(conn,handle,request,sizeof(request),false);
    if(rc){
        key=k_spin_lock(&msg_lock);if(msg_waiting==seq)msg_waiting=0;
        k_spin_unlock(&msg_lock,key);return rc;
    }
    for(unsigned i=0;i<(packet?400u:250u);i++){
        key=k_spin_lock(&msg_lock);
        if(!msg_waiting){
            rc=msg_result;
            if(!rc)memcpy(out,msg_values,sizeof(msg_values));
            k_spin_unlock(&msg_lock,key);return rc;
        }
        k_spin_unlock(&msg_lock,key);k_sleep(K_MSEC(20));
    }
    key=k_spin_lock(&msg_lock);
    if(!msg_waiting){rc=msg_result;if(!rc)memcpy(out,msg_values,sizeof(msg_values));}
    else{msg_waiting=0;rc=-ETIMEDOUT;}
    k_spin_unlock(&msg_lock,key);
    /* Late replies are ignored by sequence and connection. A new message
     * has no old ATT request buffer to inherit. Never replay a mutation. */
    return rc;
}

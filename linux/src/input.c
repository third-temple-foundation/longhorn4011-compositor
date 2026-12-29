#include "lh_input.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/ioctl.h>
#include <unistd.h>
#define BPL ((unsigned int)(sizeof(unsigned long)*CHAR_BIT))
#define WORDS(n) (((n)+BPL)/BPL)
static int bit(const unsigned long *p,unsigned int n){return (p[n/BPL]&(1UL<<(n%BPL)))!=0;}
void lh_input_decoder_init(LhInputDecoder *d){if(d)memset(d,0,sizeof(*d));}
static int key_state_get(const LhInputDecoder *d,unsigned int code){
 return (d->key_state[code/8]&(uint8_t)(1u<<(code%8)))!=0;
}
static void key_state_set(LhInputDecoder *d,unsigned int code,int pressed){
 uint8_t mask=(uint8_t)(1u<<(code%8));
 if(pressed)d->key_state[code/8]|=mask;
 else d->key_state[code/8]&=(uint8_t)~mask;
}
static void key_state_load(LhInputDecoder *d,const unsigned long *current){
 for(unsigned int code=0;code<=KEY_MAX;code++)
  key_state_set(d,code,bit(current,code));
}
uint32_t lh_input_key_to_unicode(uint16_t code,int shift,int caps_lock){
 int upper=(!!shift)^(!!caps_lock);
 switch(code){
 case KEY_A:return upper?'A':'a'; case KEY_B:return upper?'B':'b';
 case KEY_C:return upper?'C':'c'; case KEY_D:return upper?'D':'d';
 case KEY_E:return upper?'E':'e'; case KEY_F:return upper?'F':'f';
 case KEY_G:return upper?'G':'g'; case KEY_H:return upper?'H':'h';
 case KEY_I:return upper?'I':'i'; case KEY_J:return upper?'J':'j';
 case KEY_K:return upper?'K':'k'; case KEY_L:return upper?'L':'l';
 case KEY_M:return upper?'M':'m'; case KEY_N:return upper?'N':'n';
 case KEY_O:return upper?'O':'o'; case KEY_P:return upper?'P':'p';
 case KEY_Q:return upper?'Q':'q'; case KEY_R:return upper?'R':'r';
 case KEY_S:return upper?'S':'s'; case KEY_T:return upper?'T':'t';
 case KEY_U:return upper?'U':'u'; case KEY_V:return upper?'V':'v';
 case KEY_W:return upper?'W':'w'; case KEY_X:return upper?'X':'x';
 case KEY_Y:return upper?'Y':'y'; case KEY_Z:return upper?'Z':'z';
 case KEY_1:return shift?'!':'1'; case KEY_2:return shift?'@':'2';
 case KEY_3:return shift?'#':'3'; case KEY_4:return shift?'$':'4';
 case KEY_5:return shift?'%':'5'; case KEY_6:return shift?'^':'6';
 case KEY_7:return shift?'&':'7'; case KEY_8:return shift?'*':'8';
 case KEY_9:return shift?'(':'9'; case KEY_0:return shift?')':'0';
 case KEY_MINUS:return shift?'_':'-'; case KEY_EQUAL:return shift?'+':'=';
 case KEY_LEFTBRACE:return shift?'{':'[';
 case KEY_RIGHTBRACE:return shift?'}':']';
 case KEY_BACKSLASH:return shift?'|':'\\';
 case KEY_SEMICOLON:return shift?':':';';
 case KEY_APOSTROPHE:return shift?'"':'\'';
 case KEY_GRAVE:return shift?'~':'`';
 case KEY_COMMA:return shift?'<':','; case KEY_DOT:return shift?'>':'.';
 case KEY_SLASH:return shift?'?':'/'; case KEY_SPACE:return ' ';
 default:return 0;
 }
}
int lh_input_key_is_down(const LhInputDevice *devices,size_t count,
                         uint16_t code){
 int active=0;
 if((!devices&&count)||count>LH_INPUT_MAX_DEVICES||code>KEY_MAX){
  errno=EINVAL;return -1;
 }
 /*
  * Decoder state is updated before events are emitted and is reconciled with
  * EVIOCGKEY after SYN_DROPPED. Reading it here avoids one ioctl per event and
  * lets multiple keyboards and pointer devices share a physical key state.
  * A device in the SYN_DROPPED interval is excluded until its state is
  * reconciled; its stale bitmap is not authoritative.
  */
 for(size_t i=0;i<count;i++){
  if(devices[i].fd<0||(!devices[i].keyboard&&!devices[i].pointer)||
     devices[i].decoder.dropped)continue;
  active=1;
  if(key_state_get(&devices[i].decoder,code)||
     (code==BTN_LEFT&&devices[i].pointer&&
      key_state_get(&devices[i].decoder,BTN_TOUCH)))return 1;
 }
 return active?0:-1;
}
int lh_input_caps_lock_is_on(const LhInputDevice *devices,size_t count){
 unsigned long leds[WORDS(LED_MAX)];
 int queried=0;
 if((!devices&&count)||count>LH_INPUT_MAX_DEVICES){errno=EINVAL;return -1;}
 for(size_t i=0;i<count;i++){
  if(devices[i].fd<0||!devices[i].keyboard)continue;
  memset(leds,0,sizeof(leds));
  if(ioctl(devices[i].fd,EVIOCGLED(sizeof(leds)),leds)==0){
   queried=1;
   if(bit(leds,LED_CAPSL))return 1;
  }
 }
 return queried?0:-1;
}
int lh_input_decode(LhInputDecoder *d,const struct input_event *r,LhInputEmit emit,void *ctx){
 LhInputEvent e;
 if(!d||!r||!emit)return -1;
 if(r->type==EV_SYN&&r->code==SYN_DROPPED){
  d->dropped=1;
  d->sync_needed=1;
  e.kind=LH_INPUT_SYN_DROPPED;
  e.code=r->code;
  e.value=0;
  e.time_us=(int64_t)r->time.tv_sec*INT64_C(1000000)+(int64_t)r->time.tv_usec;
  return emit(&e,ctx);
 }
 if(d->dropped){if(r->type==EV_SYN&&r->code==SYN_REPORT)d->dropped=0;return 0;}
 if(r->type==EV_SYN)return 0;
 switch(r->type){case EV_KEY:
  e.kind=r->code>=BTN_MISC?LH_INPUT_POINTER_BUTTON:LH_INPUT_KEY;
  if(r->code<=KEY_MAX)key_state_set(d,r->code,r->value!=0);
  break;
 case EV_REL:e.kind=LH_INPUT_POINTER_REL;break;case EV_ABS:e.kind=LH_INPUT_POINTER_ABS;break;default:return 0;}
 e.code=r->code;e.value=r->value;e.time_us=(int64_t)r->time.tv_sec*INT64_C(1000000)+(int64_t)r->time.tv_usec;
 return emit(&e,ctx);
}
int lh_input_open_device(const char *path,char *name,size_t size){
 int fd;unsigned long bits[WORDS(EV_MAX)];
 if(!path||!*path){errno=EINVAL;return -1;}
 fd=open(path,O_RDONLY|O_NONBLOCK|O_CLOEXEC);if(fd<0)return -1;
 memset(bits,0,sizeof(bits));
 if(ioctl(fd,EVIOCGBIT(0,sizeof(bits)),bits)<0){int saved=errno;close(fd);errno=saved;return -1;}
 if(name&&size){if(ioctl(fd,EVIOCGNAME(size),name)<0)snprintf(name,size,"%s","unknown evdev device");name[size-1]='\0';}
 return fd;
}
static int open_classified(LhInputDevice *d,const char *path){
 unsigned long ev[WORDS(EV_MAX)],key[WORDS(KEY_MAX)],rel[WORDS(REL_MAX)],abs[WORDS(ABS_MAX)];
 struct input_absinfo abs_x, abs_y;
 int relative_pointer, absolute_pointer = 0;
 int fd;memset(d,0,sizeof(*d));d->fd=-1;
 fd=lh_input_open_device(path,d->name,sizeof(d->name));if(fd<0)return -1;
 memset(ev,0,sizeof(ev));memset(key,0,sizeof(key));memset(rel,0,sizeof(rel));memset(abs,0,sizeof(abs));
 if(ioctl(fd,EVIOCGBIT(0,sizeof(ev)),ev)<0)goto fail;
 if(bit(ev,EV_KEY)&&ioctl(fd,EVIOCGBIT(EV_KEY,sizeof(key)),key)<0)goto fail;
 if(bit(ev,EV_REL)&&ioctl(fd,EVIOCGBIT(EV_REL,sizeof(rel)),rel)<0)goto fail;
 if(bit(ev,EV_ABS)&&ioctl(fd,EVIOCGBIT(EV_ABS,sizeof(abs)),abs)<0)goto fail;
 relative_pointer = bit(ev,EV_REL)&&bit(rel,REL_X)&&bit(rel,REL_Y);
 if(bit(ev,EV_ABS)&&bit(abs,ABS_X)&&bit(abs,ABS_Y)&&
    ioctl(fd,EVIOCGABS(ABS_X),&abs_x)==0&&
    ioctl(fd,EVIOCGABS(ABS_Y),&abs_y)==0&&
    abs_x.maximum>abs_x.minimum&&abs_y.maximum>abs_y.minimum)
  absolute_pointer=1;
 d->keyboard=bit(ev,EV_KEY)&&bit(key,KEY_A)&&bit(key,KEY_Z)&&bit(key,KEY_ENTER);
 d->pointer=bit(ev,EV_KEY)&&(bit(key,BTN_LEFT)||bit(key,BTN_TOUCH))&&
            (relative_pointer||absolute_pointer);
 if(!d->keyboard&&!d->pointer){close(fd);errno=ENODEV;return -1;}
 if(snprintf(d->path,sizeof(d->path),"%s",path)>=(int)sizeof(d->path)){close(fd);errno=ENAMETOOLONG;return -1;}
 d->fd=fd;
 d->absolute_pointer=(unsigned int)absolute_pointer;
 if(absolute_pointer){
  d->abs_min_x=abs_x.minimum;d->abs_max_x=abs_x.maximum;
  d->abs_min_y=abs_y.minimum;d->abs_max_y=abs_y.maximum;
 }
 lh_input_decoder_init(&d->decoder);
 {
  unsigned long current[WORDS(KEY_MAX)]={0};
  if(ioctl(fd,EVIOCGKEY(sizeof(current)),current)==0)
   key_state_load(&d->decoder,current);
 }
 return 0;
fail:{int saved=errno;close(fd);errno=saved;}return -1;
}
int lh_input_discover(LhInputDevice *d,size_t cap){
 DIR *dir;struct dirent *ent;size_t count=0;
 if(!d||!cap||cap>LH_INPUT_MAX_DEVICES){errno=EINVAL;return -1;}
 for(size_t i=0;i<cap;i++){memset(&d[i],0,sizeof(d[i]));d[i].fd=-1;}
 dir=opendir("/dev/input");if(!dir)return -1;
 while((ent=readdir(dir))!=NULL&&count<cap){
  char path[LH_INPUT_PATH_SIZE];const char *s;int valid=1;
  if (strncmp(ent->d_name, "event", 5) != 0)
   continue;
  s = ent->d_name + 5;
  if (!*s)
   continue;
  for(const char *p=s;*p;p++)if(*p<'0'||*p>'9'){valid=0;break;}
  if(!valid||snprintf(path,sizeof(path),"/dev/input/%s",ent->d_name)>=(int)sizeof(path))continue;
  if(open_classified(&d[count],path)==0)count++;
 }
 closedir(dir);return (int)count;
}
void lh_input_devices_close(LhInputDevice *d,size_t count){
 if(!d)return;
 if(count>LH_INPUT_MAX_DEVICES)count=LH_INPUT_MAX_DEVICES;
 for(size_t i=0;i<count;i++)if(d[i].fd>=0){close(d[i].fd);d[i].fd=-1;}
}
int lh_input_configure_pointer_bounds(LhInputDevice *d,size_t count,
                                      uint32_t width,uint32_t height){
 if((!d&&count)||count>LH_INPUT_MAX_DEVICES||!width||!height||
    width>INT32_MAX||height>INT32_MAX){errno=EINVAL;return -1;}
 for(size_t i=0;i<count;i++){
  d[i].output_width=width;
  d[i].output_height=height;
 }
 return 0;
}
int lh_input_feed(LhInputDevice *d,const void *data,size_t size,LhInputEmit emit,void *ctx){
 const unsigned char *p=data;size_t left=size;int records=0;
 if (!d || (!data && size) || !emit ||
     d->pending_size >= sizeof(d->pending)) {
  errno = EINVAL;
  return -1;
 }
 while(left){
  if(d->pending_size){
   size_t need=sizeof(struct input_event)-d->pending_size,take=left<need?left:need;
   memcpy(d->pending+d->pending_size,p,take);d->pending_size+=take;p+=take;left-=take;
   if (d->pending_size < sizeof(struct input_event))
    continue;
   struct input_event raw;memcpy(&raw,d->pending,sizeof(raw));d->pending_size=0;
   if (lh_input_decode(&d->decoder, &raw, emit, ctx) != 0)
    return -1;
   records++;
   continue;
  }
  if (left >= sizeof(struct input_event)) {
   struct input_event raw;memcpy(&raw,p,sizeof(raw));p+=sizeof(raw);left-=sizeof(raw);
   if (lh_input_decode(&d->decoder, &raw, emit, ctx) != 0)
    return -1;
   records++;
   continue;
  }
  memcpy(d->pending,p,left);d->pending_size=left;left=0;
 }
 return records;
}
static int apply_key_state(LhInputDecoder *decoder,
                            const unsigned long *current,
                            LhInputEmit emit,void *ctx)
{
 unsigned int code;

 if(!decoder||!current||!emit)return -1;
 for(code=0;code<=KEY_MAX;code++){
  int was=key_state_get(decoder,code);
  int now=bit(current,code);
  if(was!=now){
   LhInputEvent event;
   event.kind=code>=BTN_MISC?LH_INPUT_POINTER_BUTTON:LH_INPUT_KEY;
   event.code=(uint16_t)code;
   event.value=now;
   event.time_us=0;
   /*
    * The kernel snapshot is authoritative. Publish it to the decoder before
    * callbacks so aggregate state queries observe the reconciled value.
    */
   key_state_set(decoder,code,now);
   if(emit(&event,ctx)!=0)
    return -1;
  }
 }
 decoder->sync_needed=0;
 return 0;
}

static int emit_absolute_position(LhInputEmit emit, void *ctx,
                                   int32_t x, int32_t y)
{
 LhInputEvent event = {
  .kind = LH_INPUT_POINTER_ABS,
  .code = ABS_X,
  .value = x,
  .time_us = 0
 };

 if (!emit)
  return -1;
 if (emit(&event, ctx) != 0)
  return -1;
 event.code = ABS_Y;
 event.value = y;
 return emit(&event, ctx);
}

static int resync_device_keys(LhInputDevice *d,LhInputEmit emit,void *ctx)
{
 unsigned long current[WORDS(KEY_MAX)];
 struct input_absinfo abs_x, abs_y;

 if (!d || !emit || !d->decoder.sync_needed || d->decoder.dropped ||
     !d->path[0])
  return 0;
 if (d->fd < 0) {
  errno = ENODEV;
  return -1;
 }
 memset(current,0,sizeof(current));
 if(ioctl(d->fd,EVIOCGKEY(sizeof(current)),current)<0)
  return -1;
 if (apply_key_state(&d->decoder,current,emit,ctx) != 0)
  return -1;
 if (!d->absolute_pointer)
  return 0;
 if (ioctl(d->fd,EVIOCGABS(ABS_X),&abs_x) < 0 ||
     ioctl(d->fd,EVIOCGABS(ABS_Y),&abs_y) < 0)
  return -1;
 return emit_absolute_position(emit,ctx,abs_x.value,abs_y.value);
}

typedef struct LhInputDispatch {
 LhInputDevice *device;
 LhInputEmit emit;
 void *context;
} LhInputDispatch;
static int emit_calibrated(const LhInputEvent *event,void *context){
 LhInputDispatch *dispatch=context;
 LhInputEvent mapped=*event;
 LhInputDevice *device=dispatch->device;
 if(mapped.kind==LH_INPUT_POINTER_BUTTON&&mapped.code==BTN_TOUCH)
  mapped.code=BTN_LEFT;
 if(mapped.kind==LH_INPUT_POINTER_ABS&&device->absolute_pointer){
  int32_t minimum=0,maximum=0;
  uint32_t extent=0;
  if(mapped.code==ABS_X){minimum=device->abs_min_x;maximum=device->abs_max_x;extent=device->output_width;}
  else if(mapped.code==ABS_Y){minimum=device->abs_min_y;maximum=device->abs_max_y;extent=device->output_height;}
  if(extent&&maximum>minimum){
   int64_t value=mapped.value;
   int64_t range=(int64_t)maximum-minimum;
   if(value<=minimum)mapped.value=0;
   else if(value>=maximum)mapped.value=(int32_t)(extent-1);
   else mapped.value=(int32_t)(((value-minimum)*(extent-1))/range);
  }
 }
 return dispatch->emit(&mapped,dispatch->context);
}

static int input_monotonic_ms(int64_t *value)
{
 struct timespec now;
 if(!value){errno=EINVAL;return -1;}
 if(clock_gettime(CLOCK_MONOTONIC,&now)!=0)return -1;
 if(now.tv_sec<0||
    (uint64_t)now.tv_sec>(uint64_t)((INT64_MAX-INT64_C(999))/INT64_C(1000))){
  errno=EOVERFLOW;return -1;
 }
 *value=(int64_t)now.tv_sec*INT64_C(1000)+
        (int64_t)now.tv_nsec/INT64_C(1000000);
 return 0;
}

/* Return 1 while active, 0 after expiry, and -1 for invalid arguments. */
static int input_poll_remaining_ms(int64_t deadline,int64_t now,
                                   int *timeout_ms)
{
 int64_t remaining;
 if(!timeout_ms||deadline<0||now<0){errno=EINVAL;return -1;}
 if(now>=deadline){*timeout_ms=0;return 0;}
 remaining=deadline-now;
 if(remaining>INT_MAX)remaining=INT_MAX;
 *timeout_ms=(int)remaining;
 return 1;
}

static int input_poll_deadline_self_test(void)
{
 static const struct {
  int64_t now;
  int expected_active;
  int expected_timeout;
 } cases[]={
  {0,1,10000},{1,1,9999},{5000,1,5000},
  {9999,1,1},{10000,0,0},{10001,0,0}
 };
 int timeout_ms=-1;
 size_t i;

 for(i=0;i<sizeof(cases)/sizeof(cases[0]);i++){
  int active=input_poll_remaining_ms(10000,cases[i].now,&timeout_ms);
  if(active!=cases[i].expected_active||
     timeout_ms!=cases[i].expected_timeout){
   fprintf(stderr,"INPUT_POLL_DEADLINE_FAIL case=%zu active=%d timeout=%d\n",
           i,active,timeout_ms);
   return -1;
  }
 }
 /* Repeated EINTR returns must consume one fixed deadline, not restart it. */
 for(i=0;i<10000;i++){
  int active=input_poll_remaining_ms(10000,(int64_t)i,&timeout_ms);
  if(active!=1||timeout_ms!=(int)(10000-i)){
   fprintf(stderr,"INPUT_POLL_INTERRUPT_FLOOD_FAIL elapsed=%zu timeout=%d\n",
           i,timeout_ms);
   return -1;
  }
 }
 errno=0;
 if(input_poll_remaining_ms(-1,0,&timeout_ms)!=-1||errno!=EINVAL){
  fprintf(stderr,"INPUT_POLL_INVALID_DEADLINE_FAIL errno=%d\n",errno);
  return -1;
 }
 return 0;
}

int lh_input_poll(LhInputDevice *d,size_t count,int timeout,LhInputEmit emit,void *ctx)
{
 struct pollfd fds[LH_INPUT_MAX_DEVICES];
 size_t map[LH_INPUT_MAX_DEVICES];
 nfds_t n = 0;
 int ready, total = 0;
 int wait_timeout = timeout;
 int first_poll = 1;
 int64_t deadline_ms = 0;
 int64_t now_ms = 0;

 if (!d || count > LH_INPUT_MAX_DEVICES || timeout < -1 || !emit) {
  errno = EINVAL;
  return -1;
 }
 for (size_t i = 0; i < count; ++i) {
  if (d[i].fd >= 0) {
   fds[n] = (struct pollfd){.fd = d[i].fd, .events = POLLIN};
   map[n++] = i;
  }
 }
 if (!n)
  return 0;
 if(timeout>=0){
  if(input_monotonic_ms(&now_ms)!=0)return -1;
  if(now_ms>INT64_MAX-(int64_t)timeout){errno=EOVERFLOW;return -1;}
  deadline_ms=now_ms+(int64_t)timeout;
 }
 for(;;){
  if(timeout>=0&&!first_poll){
   int remaining;
   if(input_monotonic_ms(&now_ms)!=0)return -1;
   remaining=input_poll_remaining_ms(deadline_ms,now_ms,&wait_timeout);
   if(remaining<0)return -1;
   if(remaining==0){ready=0;break;}
  }
  ready=poll(fds,n,wait_timeout);
  if(ready>=0)break;
  if(errno!=EINTR)return -1;
  first_poll=0;
 }
 if (ready <= 0)
  return ready;

 for (nfds_t i = 0; i < n; ++i) {
  LhInputDevice *dev = &d[map[i]];
  LhInputDispatch dispatch = {dev, emit, ctx};
  int drained = 0;
  int failed = 0;

  if (fds[i].revents & POLLIN) {
   size_t budget = 65536;
   while (budget) {
    unsigned char buf[4096];
    size_t request = budget < sizeof(buf) ? budget : sizeof(buf);
    ssize_t got = read(dev->fd, buf, request);
    if (got > 0) {
     size_t offset = 0;
     while (offset < (size_t)got) {
      size_t needed = sizeof(struct input_event) - dev->pending_size;
      size_t chunk = (size_t)got - offset;
      int rc;
      if (chunk > needed)
       chunk = needed;
      rc = lh_input_feed(dev, buf + offset, chunk,
                         emit_calibrated, &dispatch);
      if (rc < 0)
       return -1;
      total += rc;
      offset += chunk;
      if (resync_device_keys(dev, emit_calibrated, &dispatch) != 0) {
       failed = 1;
       break;
      }
     }
     if (failed)
      break;
     budget -= (size_t)got;
     continue;
    }
    if (got == 0) {
     drained = 1;
     break;
    }
    if (errno == EINTR)
     continue;
    if (errno == EAGAIN || errno == EWOULDBLOCK) {
     drained = 1;
     break;
    }
    drained = 1;
    failed = 1;
    break;
   }
  }
  if (dev->fd >= 0 &&
      (failed || (fds[i].revents & (POLLERR | POLLNVAL)) ||
       ((fds[i].revents & POLLHUP) &&
        (!(fds[i].revents & POLLIN) || drained)))) {
   close(dev->fd);
   dev->fd = -1;
   dev->pending_size = 0;
   {
    LhInputEvent lost = {
     .kind = LH_INPUT_SYN_DROPPED,
     .code = SYN_DROPPED,
     .value = 0,
     .time_us = 0
    };
    if (emit_calibrated(&lost, &dispatch) != 0)
     return -1;
   }
  }
 }
 return total;
}

typedef struct TestState {
 unsigned int count;
 LhInputEvent last;
 LhInputEvent history[16];
 const LhInputDecoder *state_decoder;
 unsigned int state_mismatch;
} TestState;
static int test_emit(const LhInputEvent *e,void *ctx){
 TestState *s=ctx;
 if(s->count<16)s->history[s->count]=*e;
 s->count++;
 s->last=*e;
 if(s->state_decoder&&
    (e->kind==LH_INPUT_KEY||e->kind==LH_INPUT_POINTER_BUTTON)&&
    key_state_get(s->state_decoder,e->code)!=(e->value!=0))
  s->state_mismatch=1;
 return 0;
}
int lh_input_self_test(void){
 LhInputDevice d;
 LhInputDevice aggregate[2];
 TestState s = {0};
 struct input_event r;
 int pipefd[2];
 unsigned long key_snapshot[WORDS(KEY_MAX)] = {0};

 if(input_poll_deadline_self_test()!=0)return 1;

 if(lh_input_key_to_unicode(KEY_A,0,0)!='a'||
    lh_input_key_to_unicode(KEY_A,1,0)!='A'||
    lh_input_key_to_unicode(KEY_A,0,1)!='A'||
    lh_input_key_to_unicode(KEY_A,1,1)!='a'||
    lh_input_key_to_unicode(KEY_1,0,0)!='1'||
    lh_input_key_to_unicode(KEY_1,1,0)!='!'||
    lh_input_key_to_unicode(KEY_SEMICOLON,0,0)!=';'||
    lh_input_key_to_unicode(KEY_SEMICOLON,1,0)!=':'||
    lh_input_key_to_unicode(KEY_SPACE,0,0)!=' '||
    lh_input_key_to_unicode(KEY_APOSTROPHE,0,0)!='\''||
    lh_input_key_to_unicode(KEY_APOSTROPHE,1,0)!='"'||
    lh_input_key_to_unicode(KEY_ESC,0,0)!=0)
  return 1;
 memset(aggregate,0,sizeof(aggregate));
 for(size_t i=0;i<2;i++){
  aggregate[i].fd=(int)i;
  aggregate[i].keyboard=1;
  aggregate[i].pointer=1;
  lh_input_decoder_init(&aggregate[i].decoder);
 }
 if(lh_input_key_is_down(aggregate,2,KEY_A)!=0)
  return 1;
 key_state_set(&aggregate[0].decoder,KEY_A,1);
 if(lh_input_key_is_down(aggregate,2,KEY_A)!=1)
  return 1;
 key_state_set(&aggregate[1].decoder,KEY_A,1);
 key_state_set(&aggregate[0].decoder,KEY_A,0);
 if(lh_input_key_is_down(aggregate,2,KEY_A)!=1)
  return 1;
 key_state_set(&aggregate[1].decoder,KEY_A,0);
 if(lh_input_key_is_down(aggregate,2,KEY_A)!=0)
  return 1;
 key_state_set(&aggregate[0].decoder,BTN_LEFT,1);
 key_state_set(&aggregate[1].decoder,BTN_LEFT,1);
 aggregate[0].keyboard=0;
 aggregate[1].keyboard=0;
 if(lh_input_key_is_down(aggregate,2,BTN_LEFT)!=1)
  return 1;
 key_state_set(&aggregate[0].decoder,BTN_LEFT,0);
 if(lh_input_key_is_down(aggregate,2,BTN_LEFT)!=1)
  return 1;
 key_state_set(&aggregate[1].decoder,BTN_LEFT,0);
 if(lh_input_key_is_down(aggregate,2,BTN_LEFT)!=0)
  return 1;
 key_state_set(&aggregate[0].decoder,KEY_A,1);
 aggregate[0].decoder.dropped=1;
 if(lh_input_key_is_down(aggregate,2,KEY_A)!=0)
  return 1;
 aggregate[1].keyboard=1;
 key_state_set(&aggregate[1].decoder,KEY_A,1);
 if(lh_input_key_is_down(aggregate,2,KEY_A)!=1)
  return 1;
 aggregate[1].fd=-1;
 if(lh_input_key_is_down(aggregate,2,KEY_A)!=-1)
  return 1;
 errno=0;
 if(lh_input_key_is_down(NULL,1,KEY_A)!=-1||errno!=EINVAL)
  return 1;
 memset(&d, 0, sizeof(d));
 d.fd = -1;
 lh_input_decoder_init(&d.decoder);
 memset(&r, 0, sizeof(r));
 r.type = EV_KEY;
 r.code = KEY_A;
 r.value = 1;
 r.time.tv_sec = 2;
 r.time.tv_usec = 30;

 if (lh_input_feed(&d, &r, sizeof(r) / 2, test_emit, &s) != 0 ||
     d.pending_size != sizeof(r) / 2 || s.count != 0)
  return 1;
 if (lh_input_feed(&d, (const unsigned char *)&r + sizeof(r) / 2,
                   sizeof(r) - sizeof(r) / 2, test_emit, &s) != 1 ||
     d.pending_size != 0 || s.count != 1 ||
     s.last.kind != LH_INPUT_KEY || s.last.code != KEY_A ||
     s.last.time_us != 2000030 ||
     !key_state_get(&d.decoder, KEY_A))
  return 1;

 r.type = EV_SYN;
 r.code = SYN_DROPPED;
 if (lh_input_feed(&d, &r, sizeof(r), test_emit, &s) != 1 ||
     s.count != 2 || s.last.kind != LH_INPUT_SYN_DROPPED ||
     !d.decoder.sync_needed)
  return 1;
 r.type = EV_REL;
 r.code = REL_X;
 r.value = 12;
 if (lh_input_feed(&d, &r, sizeof(r), test_emit, &s) != 1 || s.count != 2)
  return 1;
 r.type = EV_SYN;
 r.code = SYN_REPORT;
 if (lh_input_feed(&d, &r, sizeof(r), test_emit, &s) != 1 ||
     d.decoder.dropped || !d.decoder.sync_needed)
  return 1;
 key_snapshot[BTN_LEFT / BPL] |= 1UL << (BTN_LEFT % BPL);
 s.state_decoder=&d.decoder;
 if (apply_key_state(&d.decoder, key_snapshot, test_emit, &s) != 0 ||
     d.decoder.sync_needed || key_state_get(&d.decoder, KEY_A) ||
     !key_state_get(&d.decoder, BTN_LEFT) ||
     s.count != 4 || s.last.kind != LH_INPUT_POINTER_BUTTON ||
     s.last.code != BTN_LEFT || s.last.value != 1 ||
     s.state_mismatch)
  return 1;
 s.state_decoder=NULL;
 aggregate[0].decoder.dropped=0;
 if(lh_input_key_is_down(aggregate,2,BTN_LEFT)!=0)
  return 1;
 key_state_set(&aggregate[0].decoder,BTN_TOUCH,1);
 if(lh_input_key_is_down(aggregate,2,BTN_LEFT)!=1)
  return 1;
 key_state_set(&aggregate[0].decoder,BTN_TOUCH,0);
 r.type = EV_REL;
 r.code = REL_X;
 if (lh_input_feed(&d, &r, sizeof(r), test_emit, &s) != 1 ||
     s.count != 5 || s.last.kind != LH_INPUT_POINTER_REL)
  return 1;
 r.type = EV_KEY;
 r.code = BTN_LEFT;
 r.value = 1;
 if (lh_input_feed(&d, &r, sizeof(r), test_emit, &s) != 1 ||
     s.count != 6 || s.last.kind != LH_INPUT_POINTER_BUTTON)
  return 1;

 if (pipe(pipefd) != 0)
  return 1;
 d.fd = pipefd[0];
 if (write(pipefd[1], &r, sizeof(r)) != (ssize_t)sizeof(r)) {
  close(pipefd[0]);
  close(pipefd[1]);
  return 1;
 }
 close(pipefd[1]);
 if (lh_input_poll(&d, 1, 100, test_emit, &s) != 1 ||
     s.count != 8 || s.last.kind != LH_INPUT_SYN_DROPPED || d.fd != -1)
  return 1;

 if (lh_input_poll(&d, 1, 0, test_emit, &s) != 0)
  return 1;
 s = (TestState){0};

 if (pipe(pipefd) != 0)
  return 1;
 d.fd = pipefd[0];
 if (write(pipefd[1], &r, sizeof(r) / 2) != (ssize_t)(sizeof(r) / 2)) {
  close(pipefd[0]);
  close(pipefd[1]);
  return 1;
 }
 close(pipefd[1]);
 if (lh_input_poll(&d, 1, 100, test_emit, &s) != 0 ||
     d.fd != -1 || d.pending_size != 0 || s.count != 1 ||
     s.last.kind != LH_INPUT_SYN_DROPPED)
  return 1;
 s = (TestState){0};

 if(pipe(pipefd)!=0)
  return 1;
 memset(&d,0,sizeof(d));
 d.fd=pipefd[0];
 d.pointer=1;
 d.absolute_pointer=1;
 d.abs_min_x=100;d.abs_max_x=1100;
 d.abs_min_y=200;d.abs_max_y=1200;
 if(lh_input_configure_pointer_bounds(&d,1,101,51)!=0)
  return 1;
 errno=0;
 if(lh_input_configure_pointer_bounds(&d,1,0,51)!=-1||errno!=EINVAL)
  return 1;
 lh_input_decoder_init(&d.decoder);
 memset(&r,0,sizeof(r));
 r.type=EV_ABS;r.code=ABS_X;r.value=600;
 if(write(pipefd[1],&r,sizeof(r))!=(ssize_t)sizeof(r)){
  close(pipefd[0]);close(pipefd[1]);return 1;
 }
 r.code=ABS_Y;r.value=1200;
 if(write(pipefd[1],&r,sizeof(r))!=(ssize_t)sizeof(r)){
  close(pipefd[0]);close(pipefd[1]);return 1;
 }
 r.type=EV_KEY;r.code=BTN_TOUCH;r.value=1;
 if(write(pipefd[1],&r,sizeof(r))!=(ssize_t)sizeof(r)){
  close(pipefd[0]);close(pipefd[1]);return 1;
 }
 close(pipefd[1]);
 if(lh_input_poll(&d,1,100,test_emit,&s)!=3||
    s.count!=4||s.history[0].kind!=LH_INPUT_POINTER_ABS||
    s.history[0].code!=ABS_X||s.history[0].value!=50||
    s.history[1].kind!=LH_INPUT_POINTER_ABS||
    s.history[1].code!=ABS_Y||s.history[1].value!=50||
    s.history[2].kind!=LH_INPUT_POINTER_BUTTON||
    s.history[2].code!=BTN_LEFT||s.history[2].value!=1||
    s.history[3].kind!=LH_INPUT_SYN_DROPPED||d.fd!=-1)
  return 1;
 {
  LhInputDispatch dispatch = {&d, test_emit, &s};
  s = (TestState){0};
  if (emit_absolute_position(emit_calibrated,&dispatch,600,1200) != 0 ||
      s.count != 2 ||
      s.history[0].kind != LH_INPUT_POINTER_ABS ||
      s.history[0].code != ABS_X || s.history[0].value != 50 ||
      s.history[1].kind != LH_INPUT_POINTER_ABS ||
      s.history[1].code != ABS_Y || s.history[1].value != 50)
   return 1;
 }
 return 0;
}

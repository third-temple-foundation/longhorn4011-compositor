#include "lh_input.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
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
 int fd;memset(d,0,sizeof(*d));d->fd=-1;
 fd=lh_input_open_device(path,d->name,sizeof(d->name));if(fd<0)return -1;
 memset(ev,0,sizeof(ev));memset(key,0,sizeof(key));memset(rel,0,sizeof(rel));memset(abs,0,sizeof(abs));
 if(ioctl(fd,EVIOCGBIT(0,sizeof(ev)),ev)<0)goto fail;
 if(bit(ev,EV_KEY)&&ioctl(fd,EVIOCGBIT(EV_KEY,sizeof(key)),key)<0)goto fail;
 if(bit(ev,EV_REL)&&ioctl(fd,EVIOCGBIT(EV_REL,sizeof(rel)),rel)<0)goto fail;
 if(bit(ev,EV_ABS)&&ioctl(fd,EVIOCGBIT(EV_ABS,sizeof(abs)),abs)<0)goto fail;
 d->keyboard=bit(ev,EV_KEY)&&bit(key,KEY_A)&&bit(key,KEY_Z)&&bit(key,KEY_ENTER);
 d->pointer=bit(ev,EV_KEY)&&bit(key,BTN_LEFT)&&
  ((bit(ev,EV_REL)&&bit(rel,REL_X)&&bit(rel,REL_Y))||(bit(ev,EV_ABS)&&bit(abs,ABS_X)&&bit(abs,ABS_Y)));
 if(!d->keyboard&&!d->pointer){close(fd);errno=ENODEV;return -1;}
 if(snprintf(d->path,sizeof(d->path),"%s",path)>=(int)sizeof(d->path)){close(fd);errno=ENAMETOOLONG;return -1;}
 d->fd=fd;lh_input_decoder_init(&d->decoder);return 0;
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
   if(emit(&event,ctx)!=0)
    return -1;
   key_state_set(decoder,code,now);
  }
 }
 decoder->sync_needed=0;
 return 0;
}

static int resync_device_keys(LhInputDevice *d,LhInputEmit emit,void *ctx)
{
 unsigned long current[WORDS(KEY_MAX)];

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
 return apply_key_state(&d->decoder,current,emit,ctx);
}

int lh_input_poll(LhInputDevice *d,size_t count,int timeout,LhInputEmit emit,void *ctx)
{
 struct pollfd fds[LH_INPUT_MAX_DEVICES];
 size_t map[LH_INPUT_MAX_DEVICES];
 nfds_t n = 0;
 int ready, total = 0;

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
 do {
  ready = poll(fds, n, timeout);
 } while (ready < 0 && errno == EINTR);
 if (ready <= 0)
  return ready;

 for (nfds_t i = 0; i < n; ++i) {
  LhInputDevice *dev = &d[map[i]];
  int drained = 0;
  int failed = 0;

  if (fds[i].revents & POLLIN) {
   size_t budget = 65536;
   while (budget) {
    unsigned char buf[4096];
    size_t request = budget < sizeof(buf) ? budget : sizeof(buf);
    ssize_t got = read(dev->fd, buf, request);
    if (got > 0) {
     int rc = lh_input_feed(dev, buf, (size_t)got, emit, ctx);
     if (rc < 0)
      return -1;
     total += rc;
     if (resync_device_keys(dev, emit, ctx) != 0) {
      failed = 1;
      break;
     }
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
  }
 }
 return total;
}

typedef struct TestState{unsigned int count;LhInputEvent last;}TestState;
static int test_emit(const LhInputEvent *e,void *ctx){TestState *s=ctx;s->count++;s->last=*e;return 0;}
int lh_input_self_test(void){
 LhInputDevice d;
 TestState s = {0};
 struct input_event r;
 int pipefd[2];
 unsigned long key_snapshot[WORDS(KEY_MAX)] = {0};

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
 if (apply_key_state(&d.decoder, key_snapshot, test_emit, &s) != 0 ||
     d.decoder.sync_needed || key_state_get(&d.decoder, KEY_A) ||
     !key_state_get(&d.decoder, BTN_LEFT) ||
     s.count != 4 || s.last.kind != LH_INPUT_POINTER_BUTTON ||
     s.last.code != BTN_LEFT || s.last.value != 1)
  return 1;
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
     s.count != 7 || d.fd != -1)
  return 1;

 if (lh_input_poll(&d, 1, 0, test_emit, &s) != 0)
  return 1;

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
     d.fd != -1 || d.pending_size != 0 || s.count != 7)
  return 1;
 return 0;
}

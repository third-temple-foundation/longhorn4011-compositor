#include "lh_linux.h"
#include "lh_input.h"
#include "lh_compositor.h"
#include "lh_protocol.h"
#include "lh_client.h"
#include "lh_shell.h"
#include "lh_process.h"
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void usage(const char *p){fprintf(stderr,"usage:\n  %s --self-test\n  %s --probe /dev/dri/cardN\n  %s --modeset-test /dev/dri/cardN [seconds]\n  %s --run /dev/dri/cardN\n  %s --input-list\n  %s --input-watch [seconds]\n",p,p,p,p,p,p);}
static int parse_seconds(const char *s,unsigned int *v){char *end=NULL;unsigned long n;errno=0;n=strtoul(s,&end,10);if(errno||end==s||*end||!n||n>60)return -1;*v=(unsigned int)n;return 0;}
static int print_event(const LhInputEvent *e,void *ctx){(void)ctx;printf("INPUT kind=%u code=%u value=%" PRId32 " time_us=%" PRId64 "\n",(unsigned)e->kind,(unsigned)e->code,e->value,e->time_us);return 0;}
static int input_list(void){LhInputDevice d[LH_INPUT_MAX_DEVICES];int n=lh_input_discover(d,LH_INPUT_MAX_DEVICES);if(n<0){perror("evdev discovery");return 1;}printf("EVDEV_DEVICE_COUNT=%d\n",n);for(int i=0;i<n;i++)printf("DEVICE path=%s name=%s keyboard=%u pointer=%u\n",d[i].path,d[i].name,d[i].keyboard,d[i].pointer);lh_input_devices_close(d,(size_t)n);return 0;}
static int input_watch(unsigned int seconds){LhInputDevice d[LH_INPUT_MAX_DEVICES];int n=lh_input_discover(d,LH_INPUT_MAX_DEVICES);if(n<0){perror("evdev discovery");return 1;}printf("EVDEV_WATCH_DEVICES=%d duration=%u\n",n,seconds);fflush(stdout);for(unsigned int i=0;i<seconds;i++){if(lh_input_poll(d,(size_t)n,1000,print_event,NULL)<0){perror("evdev poll");lh_input_devices_close(d,(size_t)n);return 1;}fflush(stdout);}lh_input_devices_close(d,(size_t)n);return 0;}
static int self_test(void){int failed=0;if(lh_drm_self_test()==0)puts("DRM_MEMORY_TEST=PASS");else{puts("DRM_MEMORY_TEST=FAIL");failed=1;}if(lh_drm_scanout_copy_self_test()==0)puts("DAMAGE_SCANOUT_TEST=PASS");else{puts("DAMAGE_SCANOUT_TEST=FAIL");failed=1;}if(lh_drm_double_buffer_self_test()==0)puts("DOUBLE_BUFFER_PARITY_TEST=PASS");else{puts("DOUBLE_BUFFER_PARITY_TEST=FAIL");failed=1;}if(lh_drm_crtc_selection_self_test()==0)puts("DRM_CRTC_SELECTION_TEST=PASS");else{puts("DRM_CRTC_SELECTION_TEST=FAIL");failed=1;}if(lh_drm_desktop_input_self_test()==0)puts("DESKTOP_INPUT_ROUTING_TEST=PASS");else{puts("DESKTOP_INPUT_ROUTING_TEST=FAIL");failed=1;}if(lh_input_self_test()==0)puts("EVDEV_STREAM_TEST=PASS");else{puts("EVDEV_STREAM_TEST=FAIL");failed=1;}if(lh_surface_self_test()==0)puts("SOFTWARE_SURFACE_TEST=PASS");else{puts("SOFTWARE_SURFACE_TEST=FAIL");failed=1;}if(lh_compositor_self_test()==0)puts("COMPOSITOR_SCENE_TEST=PASS");else{puts("COMPOSITOR_SCENE_TEST=FAIL");failed=1;}if(lh_protocol_queue_self_test()==0)puts("PROTOCOL_QUEUE_TEST=PASS");else{puts("PROTOCOL_QUEUE_TEST=FAIL");failed=1;}if(lh_protocol_overflow_self_test()==0)puts("PROTOCOL_OVERFLOW_TEST=PASS");else{puts("PROTOCOL_OVERFLOW_TEST=FAIL");failed=1;}if(lh_client_transport_self_test()==0)puts("CLIENT_TRANSPORT_TEST=PASS");else{puts("CLIENT_TRANSPORT_TEST=FAIL");failed=1;}if(lh_protocol_self_test()==0)puts("LOCAL_PROTOCOL_TEST=PASS");else{puts("LOCAL_PROTOCOL_TEST=FAIL");failed=1;}if(lh_shell_self_test()==0)puts("PLEX_SHELL_TEST=PASS");else{puts("PLEX_SHELL_TEST=FAIL");failed=1;}if(lh_process_self_test()==0)puts("PROCESS_SUPERVISOR_TEST=PASS");else{puts("PROCESS_SUPERVISOR_TEST=FAIL");failed=1;}puts(failed?"SELF_TEST=FAIL":"SELF_TEST=PASS");return failed;}
int main(int argc,char **argv){
 if(argc==2&&!strcmp(argv[1],"--self-test"))return self_test();
 if(argc==2&&!strcmp(argv[1],"--input-list"))return input_list();
 if(argc==3&&!strcmp(argv[1],"--run"))return lh_drm_compositor_run(argv[2]);
 if((argc==2||argc==3)&&!strcmp(argv[1],"--input-watch")){unsigned int s=10;if(argc==3&&parse_seconds(argv[2],&s)){fprintf(stderr,"seconds must be an integer from 1 to 60\n");return 2;}return input_watch(s);}
 if(argc==3&&!strcmp(argv[1],"--probe"))return lh_drm_probe(argv[2]);
 if((argc==3||argc==4)&&!strcmp(argv[1],"--modeset-test")){unsigned int s=5;if(argc==4&&parse_seconds(argv[3],&s)){fprintf(stderr,"seconds must be an integer from 1 to 60\n");return 2;}return lh_drm_modeset_test(argv[2],s);}
 usage(argv[0]);return 2;
}

#define _GNU_SOURCE
#include <errno.h>
#include <glob.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static const char framebuffer_config[]="slax-framebuffer.conf";

/* Preserve an administrator's selected Xorg configuration. */
static int has_explicit_config(char **arguments)
{
   const char *config=getenv("XORGCONFIG");
   if (config && *config) return 1;
   if (access("/etc/X11/xorg.conf",F_OK)==0 || access("/etc/xorg.conf",F_OK)==0) return 1;
   for (char **arg=arguments+1; *arg; arg++)
      if (!strcmp(*arg,"-config") || !strcmp(*arg,"-configdir")) return 1;
   return 0;
}

/* Graphics fallback requires a registered character device. */
static int is_character_device(const char *path)
{
   struct stat device;
   return stat(path,&device)==0 && S_ISCHR(device.st_mode);
}

/* Look for DRM primary devices, excluding render and control nodes. */
static int has_drm_card(void)
{
   glob_t cards={0};
   int found=0;
   if (!glob("/dev/dri/card[0-9]*",GLOB_NOSORT,NULL,&cards)) {
      for (size_t i=0; i<cards.gl_pathc; i++) {
         if (!is_character_device(cards.gl_pathv[i])) continue;
         found=1;
         break;
      }
   }
   globfree(&cards);
   return found;
}

/* Preserve the emergency graphics choice from the boot menu. */
static int booted_with_nomodeset(void)
{
   FILE *cmdline=fopen("/proc/cmdline","r");
   if (!cmdline) return 0;
   char *line=NULL;
   size_t capacity=0;
   int found=0;
   if (getline(&line,&capacity,cmdline)>0) {
      for (char *arg=strtok(line," \t\r\n"); arg; arg=strtok(NULL," \t\r\n")) {
         if (strcmp(arg,"nomodeset")) continue;
         found=1;
         break;
      }
   }
   free(line);
   fclose(cmdline);
   return found;
}

/* Apply LightDM's saved virtual monitor modes before Xorg makes them visible. */
static void use_saved_layout(char **arguments)
{
   for (char **arg=arguments+1; *arg; arg++) {
      if ((*arg)[0]!=':') continue;
      const char *display=*arg+1;
      if (!*display || display[strspn(display,"0123456789")]) continue;
      char path[128];
      int length=snprintf(path,sizeof(path),"/run/lightdm/slax-display-%s.conf",display);
      if (length>0 && length<(int)sizeof(path) && access(path,R_OK)==0) setenv("XORGCONFIG",path,1);
      return;
   }
}

/* Keep the same display number, VT and authorization on every attempt. */
static void run_xserver(int count, char **arguments, const char *config, int use_layout)
{
   char *command[count+5];
   int next=0;
   command[next++]="/usr/bin/X";
   command[next++]="-nolisten";
   command[next++]="tcp";
   if (config) {
      command[next++]="-config";
      command[next++]=(char *)config;
   }
   else if (use_layout) use_saved_layout(arguments);
   memcpy(command+next,arguments+1,count*sizeof(*arguments));
   execv(command[0],command);
   perror(command[0]);
   _exit(127);
}

/* Relay Xorg's ready signal and distinguish startup failures from session exits. */
static int wait_for_xserver(pid_t server, pid_t manager, const sigset_t *signals, int allow_reset, int *retry)
{
   int ready=0, stopping=0, status=0;
   *retry=0;
   while (1) {
      siginfo_t info;
      int received=sigwaitinfo(signals,&info);
      if (received<0 && errno==EINTR) continue;
      if (received<0) return 1;
      if (received==SIGUSR1 && info.si_pid==server && !stopping && (!ready || allow_reset)) {
         ready=1;
         if (manager>1 && getppid()==manager) kill(manager,SIGUSR1);
      }
      if (received==SIGHUP && allow_reset && info.si_pid==manager) {
         if (ready && !stopping) kill(server,SIGHUP);
      } else if (received==SIGTERM || received==SIGINT || received==SIGHUP) {
         stopping=1;
         kill(server,SIGTERM);
      }
      if (received==SIGCHLD && waitpid(server,&status,WNOHANG)==server) break;
   }
   if (stopping) return 0;
   int result=WIFEXITED(status) ? WEXITSTATUS(status) : 128+WTERMSIG(status);
   *retry=!ready && result!=0 && result!=127;
   return result;
}

/* Run native graphics first, except for the explicit nomodeset boot choice. */
int main(int argc, char **argv)
{
   int use_layout=1;
   if (argc>1 && !strcmp(argv[1],"--startx")) {
      argc--;
      argv++;
      use_layout=0;
   }
   if (has_explicit_config(argv)) run_xserver(argc,argv,NULL,0);

   int drm=has_drm_card(), framebuffer=is_character_device("/dev/fb0");
   int framebuffer_first=framebuffer && !drm && booted_with_nomodeset();
   const char *attempts[4];
   int count=0;
   attempts[count++]=framebuffer_first ? framebuffer_config : NULL;
   if (drm) attempts[count++]="slax-modesetting.conf";
   if (framebuffer && !framebuffer_first) attempts[count++]=framebuffer_config;
   if (access("/sys/firmware/efi",F_OK)!=0) attempts[count++]="slax-vesa.conf";
   if (count==1) run_xserver(argc,argv,attempts[0],use_layout);

   sigset_t signals, inherited;
   sigemptyset(&signals);
   sigaddset(&signals,SIGUSR1);
   sigaddset(&signals,SIGCHLD);
   sigaddset(&signals,SIGTERM);
   sigaddset(&signals,SIGINT);
   sigaddset(&signals,SIGHUP);
   if (sigprocmask(SIG_BLOCK,&signals,&inherited)) return 1;
   /* LightDM and xinit request the Xorg notification with inherited SIG_IGN. */
   struct sigaction ready_signal;
   if (sigaction(SIGUSR1,NULL,&ready_signal)) return 1;
   pid_t manager=ready_signal.sa_handler==SIG_IGN ? getppid() : 0;
   signal(SIGUSR1,SIG_DFL);
   signal(SIGCHLD,SIG_DFL);

   pid_t supervisor=getpid();
   int result=1;
   for (int i=0; i<count; i++) {
      if (i) fprintf(stderr,"Slax Xorg: retrying with %s\n",attempts[i]);
      pid_t server=fork();
      if (server<0) return 1;
      if (!server) {
         prctl(PR_SET_PDEATHSIG,SIGTERM);
         if (getppid()!=supervisor) _exit(1);
         signal(SIGUSR1,SIG_IGN);
         sigprocmask(SIG_SETMASK,&inherited,NULL);
         run_xserver(argc,argv,attempts[i],use_layout);
      }
      int retry;
      result=wait_for_xserver(server,manager,&signals,use_layout && manager>1,&retry);
      if (!retry) break;
   }
   return result;
}

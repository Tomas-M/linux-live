#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* Preserve an administrator's selected Xorg configuration. */
static int has_explicit_config(char **arguments)
{
   if (getenv("XORGCONFIG") || access("/etc/X11/xorg.conf",F_OK)==0) return 1;
   for (char **arg=arguments+1; *arg; arg++)
      if (!strcmp(*arg,"-config") || !strcmp(*arg,"-configdir")) return 1;
   return 0;
}

/* Retry failed autodetection only when a firmware framebuffer is available. */
static int can_use_framebuffer(char **arguments)
{
   struct stat fb;
   return !has_explicit_config(arguments) && !stat("/dev/fb0",&fb) && S_ISCHR(fb.st_mode);
}

/* Apply LightDM's saved virtual monitor modes before Xorg makes them visible. */
static void use_saved_layout(char **arguments)
{
   if (has_explicit_config(arguments)) return;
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

/* Share the normal Xorg command and nomodeset handling with startx. */
static void run_xserver(char **arguments)
{
   use_saved_layout(arguments);
   arguments[0]="/etc/X11/xinit/xserverrc";
   execv(arguments[0],arguments);
   perror(arguments[0]);
   _exit(127);
}

/* LightDM accepts Xorg's ready signal only from the child it started. */
int main(int argc, char **argv)
{
   (void)argc;
   if (!can_use_framebuffer(argv)) run_xserver(argv);

   sigset_t signals, inherited;
   sigemptyset(&signals);
   sigaddset(&signals,SIGUSR1);
   sigaddset(&signals,SIGCHLD);
   sigaddset(&signals,SIGTERM);
   sigaddset(&signals,SIGINT);
   sigaddset(&signals,SIGHUP);
   if (sigprocmask(SIG_BLOCK,&signals,&inherited)) return 1;
   signal(SIGUSR1,SIG_DFL);
   signal(SIGCHLD,SIG_DFL);

   pid_t manager=getppid(), supervisor=getpid();
   pid_t server=fork();
   if (server<0) return 1;
   if (!server) {
      prctl(PR_SET_PDEATHSIG,SIGTERM);
      if (getppid()!=supervisor) _exit(1);
      signal(SIGUSR1,SIG_IGN);
      sigprocmask(SIG_SETMASK,&inherited,NULL);
      run_xserver(argv);
   }

   int ready=0, stopping=0, status=0;
   while (1) {
      siginfo_t info;
      int received=sigwaitinfo(&signals,&info);
      if (received<0 && errno==EINTR) continue;
      if (received<0) return 1;
      if (received==SIGUSR1 && info.si_pid==server && !ready && !stopping) {
         ready=1;
         if (getppid()==manager) kill(manager,SIGUSR1);
      }
      if (received==SIGTERM || received==SIGINT || received==SIGHUP) {
         stopping=1;
         kill(server,SIGTERM);
      }
      if (received==SIGCHLD && waitpid(server,&status,WNOHANG)==server) break;
   }
   if (stopping) return 0;
   if (ready || (WIFEXITED(status) && WEXITSTATUS(status)==0))
      return WIFEXITED(status) ? WEXITSTATUS(status) : 128+WTERMSIG(status);

   /* Retry only the failed startup. Once ready, Xorg owns its normal lifecycle. */
   signal(SIGUSR1,SIG_IGN);
   sigprocmask(SIG_SETMASK,&inherited,NULL);
   if (setenv("XORGCONFIG","slax-framebuffer.conf",1)) return 1;
   run_xserver(argv);
}

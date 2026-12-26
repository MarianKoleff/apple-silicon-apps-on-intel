#include <spawn.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
extern char**environ; int main(int c,char**v){ pid_t p; int s; int e=(strchr(v[1],47)?posix_spawn:posix_spawnp)(&p,v[1],0,0,v+1,environ); if(e){printf("spawn: %s\n",strerror(e));return 1;} waitpid(p,&s,0); printf("agent exit %d\n",WIFEXITED(s)?WEXITSTATUS(s):-WTERMSIG(s)); return 0; }

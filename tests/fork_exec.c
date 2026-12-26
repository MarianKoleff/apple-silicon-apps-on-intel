#include <stdio.h>
#include <unistd.h>
#include <sys/wait.h>
int main(void){ for(int i=0;i<2;i++){ pid_t p=fork(); if(!p) _exit(7); int st; waitpid(p,&st,0); printf("plain fork %d: %s %d\n",i,WIFEXITED(st)?"exit":"SIGNAL",WIFEXITED(st)?WEXITSTATUS(st):WTERMSIG(st)); } return 0; }

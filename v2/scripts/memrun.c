#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/resource.h>
/* memrun OUTFILE cmd args...: runs cmd and writes the peak resident set size (KB) of the child to OUTFILE */
int main(int c,char**v){ if(c<3) return 2; pid_t p=fork();
 if(p==0){ execvp(v[2],v+2); _exit(127);} int st; struct rusage ru;
 wait4(p,&st,0,&ru); FILE*f=fopen(v[1],"w"); if(f){fprintf(f,"%ld\n",ru.ru_maxrss);fclose(f);}
 if(WIFEXITED(st)) return WEXITSTATUS(st); return 128+WTERMSIG(st);}

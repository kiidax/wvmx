#include <pthread.h>

typedef struct Lock Lock;
struct Lock {
	pthread_mutex_t lock;
};

typedef struct QLock QLock;
struct QLock {
	pthread_mutex_t lock;
};

typedef struct Rendez Rendez;
struct Rendez {
	QLock *l;
	pthread_cond_t cond;
};

typedef struct Channel Channel;

typedef struct Alt Alt;
struct Alt {

};

void     threadmain(int argc, char *argv[]);
int      proccreate(void (*fn)(void*), void *arg, uint stacksize);
int      procrfork(void (*fn)(void*), void *arg, uint stacksize, int rforkflag);
int      threadcreate(void (*fn)(void*), void *arg, uint stacksize);
void     threadexits(char *status);
void     threadexitsall(char *status);
void     yield(void);
int      threadid(void);
int      threadgetgrp(void);
int      threadsetgrp(int group);
int      threadpid(int id);
void     threadint(int id);
void     threadintgrp(int group);
void     threadkill(int id);
void     threadkillgrp(int group);
void     threadsetname(char *fmt, ...);
char*    threadgetname(void);
void**   threaddata(void);
void**   procdata(void);
Channel* chancreate(int elsize, int nel);
void     chanfree(Channel *c);
int      alt(Alt *alts);
int      recv(Channel *c, void *v);
void*    recvp(Channel *c);
ulong    recvul(Channel *c);
int      nbrecv(Channel *c, void *v);
void*    nbrecvp(Channel *c);
ulong    nbrecvul(Channel *c);
int      send(Channel *c, void *v);
int      sendp(Channel *c, void *v);
int      sendul(Channel *c, ulong v);
int      nbsend(Channel *c, void *v);
int      nbsendp(Channel *c, void *v);
int      nbsendul(Channel *c, ulong v);
int      chanprint(Channel *c, char *fmt, ...);
int      chanclose(Channel *c);
void     procexecl(Channel *cpid, char *file, ...);
void     procexec(Channel *cpid, char *file, char *args[]);
Channel* threadwaitchan(void);
int      threadnotify(int (*f)(void*, char*), int in);

#define lockinit(_lock) pthread_mutex_init(&(_lock)->lock, nil)
void lock(Lock *lock);
void unlock(Lock *lock);

#define qlockinit(_lock) pthread_mutex_init(&(_lock)->lock, nil)
void qlock(QLock *lock);
void qunlock(QLock *lock);

void rendezinit(Rendez *r);
void rsleep(Rendez *);
void rwakeup(Rendez *);
void rwakeupall(Rendez *);

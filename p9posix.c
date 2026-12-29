#include <u.h>
#include <libc.h>
#include <thread.h>

#undef open

#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <stdarg.h>

struct Channel {
	pthread_mutex_t lock;
	pthread_cond_t incond;
	pthread_cond_t outcond;
	int elsize;
	int nel;
	int n;
	int head;
	char data[];
};

char *argv0;

int
p9_open(char *fn, int mode)
{
#ifdef O_BINARY
	/* For Windows */
	mode |= O_BINARY;
#endif
	return open(fn, mode);
}

void
sysfatal(char *fmt, ...)
{
	va_list arg;

	va_start(arg, fmt);
	vfprintf(stderr, fmt, arg);
	va_end(arg);
	fprintf(stderr, "\n");
	fflush(stderr);
	abort();
}

int      proccreate(void (*fn)(void*), void *arg, uint stacksize)
{
	pthread_t thread;
	int r;
	r = pthread_create(&thread, NULL, (void*)fn, arg);
	printf("proccreate: %d\n", r);
	return r;
}

int
procrfork(void (*fn)(void*), void *arg, uint stacksize, int rforkflag)
{
	sysfatal("procrfork: not implemented");
	return 0;
}

int
threadcreate(void (*fn)(void*), void *arg, uint stacksize)
{
	pthread_t thread;
	int r;
	r = pthread_create(&thread, NULL, (void*)fn, arg);
	printf("threadcreate");
	return r;
}

void
threadexits(char *status)
{
	sysfatal("threadexits: not implemented");
}

void
threadexitsall(char *status)
{
	sysfatal("threadexitsall: not implemented");
}

void
yield(void)
{
	sysfatal("yield: not implemented");
}

int
threadid(void)
{
	// sysfatal("threadid: not implemented");
	return pthread_self();
}

int
threadgetgrp(void)
{
	sysfatal("threadgetgrp: not implemented");
	return 0;
}

int
threadsetgrp(int group)
{
	sysfatal("threadsetgrp: not implemented");
	return 0;
}

int
threadpid(int id)
{
	sysfatal("threadpid: not implemented");
	return 0;
}

void
threadint(int id)
{
	// sysfatal("threadint: not implemented");
}

void
threadintgrp(int group)
{
	sysfatal("threadintgrp: not implemented");
}

void
threadkill(int id)
{
	sysfatal("threadkill: not implemented");
}

void
threadkillgrp(int group)
{
	sysfatal("threadkillgrp: not implemented");
}

void
threadsetname(char *fmt, ...)
{
	// sysfatal("threadsetname: not implemented");
}

char *
threadgetname(void)
{
	sysfatal("threadgetname: not implemented");
	return nil;
}

void **
threaddata(void)
{
	sysfatal("threaddata: not implemented");
	return nil;
}

void **
procdata(void)
{
	sysfatal("procdata: not implemented");
	return nil;
}

Channel *
chancreate(int elsize, int nel)
{
	Channel *c;
	size_t sz;

	sz = sizeof(Channel) + (size_t)elsize * (size_t)nel;
	c = malloc(sz);
	if(c == nil)
		return nil;
	memset(c, 0, sz);
	c->elsize = elsize;
	c->nel = nel;
	pthread_mutex_init(&c->lock, nil);
	pthread_cond_init(&c->incond, nil);
	pthread_cond_init(&c->outcond, nil);
	return c;
}

void
chanfree(Channel *c)
{
	if(c == nil)
		return;
	pthread_cond_destroy(&c->outcond);
	pthread_cond_destroy(&c->incond);
	pthread_mutex_destroy(&c->lock);
	free(c);
}

int
alt(Alt *alts)
{
	sysfatal("alt: not implemented");
	return 0;
}

static int
recv_(Channel *c, void *v, int nb)
{
	int r;
	pthread_mutex_lock(&c->lock);
	for(;;){
		if(c->n > 0){
			memcpy(v, &c->data[c->elsize * c->head], c->elsize);
			c->n--;
			c->head++;
			if(c->head >= c->nel)
				c->head = 0;
			r = 1;
			pthread_cond_signal(&c->outcond);
			break;
		}else{
			if(nb){
				r = 0;
				break;
			}else{
				// printf("recv: wait\n");
				pthread_cond_wait(&c->incond, &c->lock);
				// printf("recv: wake\n");
			}
		}
	}
	pthread_mutex_unlock(&c->lock);
	return r;
}

int
recv(Channel *c, void *v)
{
	return recv_(c, v, 0);
}

void *
recvp(Channel *c)
{
	sysfatal("recvp: not implemented");
	return nil;
}

ulong
recvul(Channel *c)
{
	sysfatal("recvul: not implemented");
	return 0;
}

int
nbrecv(Channel *c, void *v)
{
	return recv_(c, v, 1);
}

void *
nbrecvp(Channel *c)
{
	sysfatal("nbrecvp: not implemented");
	return nil;
}

ulong
nbrecvul(Channel *c)
{
	sysfatal("nbrecvul: not implemented");
	return 0;
}

static int
send_(Channel *c, void *v, int nb)
{
	int r, tail;
	pthread_mutex_lock(&c->lock);
	for(;;){
		if(c->n < c->nel){
			tail = (c->head + c->n) % c->nel;
			memcpy(&c->data[c->elsize * tail], v, c->elsize);
			c->n++;
			r = 1;
			pthread_cond_signal(&c->incond);
			break;
		}else{
			if(nb){
				r = 0;
				break;
			}else{
				// printf("send: wait\n");
				pthread_cond_wait(&c->outcond, &c->lock);
				// printf("send: wake\n");
			}
		}
	}
	pthread_mutex_unlock(&c->lock);
	return r;
}

int
send(Channel *c, void *v)
{
	return send_(c, v, 0);
}

int
sendp(Channel *c, void *v)
{
	sysfatal("sendp: not implemented");
	return 0;
}

int
sendul(Channel *c, ulong v)
{
	return send(c, &v);
}

int
nbsend(Channel *c, void *v)
{
	return send_(c, v, 1);
}

int
nbsendp(Channel *c, void *v)
{
	sysfatal("nbsendp: not implemented");
	return 0;
}

int
nbsendul(Channel *c, ulong v)
{
	sysfatal("nbsendul: not implemented");
	return 0;
}

int
chanprint(Channel *c, char *fmt, ...)
{
	sysfatal("chanprint: not implemented");
	return 0;
}

int
chanclose(Channel *c)
{
	sysfatal("chanclose: not implemented");
	return 0;
}

void
procexecl(Channel *cpid, char *file, ...)
{
	sysfatal("procexecl: not implemented");
}

void
procexec(Channel *cpid, char *file, char *args[])
{
	sysfatal("procexec: not implemented");
}

Channel *
threadwaitchan(void)
{
	sysfatal("threadwaitchan: not implemented");
	return nil;
}

int
threadnotify(int (*f)(void*, char*), int in)
{
	sysfatal("threadnotify: not implemented");
	return 0;
}

vlong timerevent = -1;
int timerid;
pthread_mutex_t timerlock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t timercond = PTHREAD_COND_INITIALIZER;
enum { MSEC = 1000*1000, MinSleep = MSEC, SleeperPoll = 2000*MSEC } ;

int
waittimer(void (*fn)(void), int minsleep, int sleeperpoll)
{
	extern uvlong nanosec(void);
	vlong then, now, dt, adj;

	adj = 0;
	for(;;){
		pthread_mutex_lock(&timerlock);
		then = timerevent;
		now = nanosec();
		if(then <= now) timerevent = now + sleeperpoll;
		pthread_mutex_unlock(&timerlock);
		if(then > now){
			dt = then - now;
			if(dt+adj >= minsleep){
				struct timespec ts;
				ts.tv_sec = time(NULL);
				ts.tv_nsec = 0;
				ts.tv_sec += (dt + adj) / (1000 * MSEC);
				ts.tv_nsec += (dt + adj) % (1000 * MSEC);
				pthread_mutex_lock(&timerlock);
				int r = pthread_cond_timedwait(&timercond, &timerlock, &ts);
				if (r == ETIMEDOUT){
					// printf("sleepwakeup\n");
				}
				pthread_mutex_unlock(&timerlock);
				continue;
			}
			adj = dt;
		}
		// sendul(sleepch, 0);
		fn();
	}
}

int halton = 0;
pthread_mutex_t haltlock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t haltcond = PTHREAD_COND_INITIALIZER;

void
halt(void)
{
	int r;
	pthread_mutex_lock(&haltlock);
	while(!halton){
		r = pthread_cond_wait(&haltcond, &haltlock);
	}
	pthread_mutex_unlock(&haltlock);
}

void
unhalt(int on)
{
	int r;
	pthread_mutex_lock(&haltlock);
	halton = on;
	r = pthread_cond_signal(&haltcond);
	pthread_mutex_unlock(&haltlock);
}

void lock(Lock *l)
{
	pthread_mutex_lock(&l->lock);
}

void unlock(Lock *l)
{
	pthread_mutex_unlock(&l->lock);
}

void qlock(QLock *l)
{
	pthread_mutex_lock(&l->lock);
}

void qunlock(QLock *l)
{
	pthread_mutex_unlock(&l->lock);
}

void
rendezinit(Rendez *r)
{
	pthread_cond_init(&r->cond, nil);
}

void rsleep(Rendez *r)
{
	pthread_cond_wait(&r->cond, &r->l->lock);
}

void rwakeup(Rendez *r)
{
	pthread_cond_signal(&r->cond);
}

void rwakeupall(Rendez *r)
{
	pthread_cond_broadcast(&r->cond);
}

int dial(char *addr, char *local, char *dir, int *cfdp)
{
	return -1;
}

char* netmkaddr(char *addr, char *defnet, char *defsrv)
{
	return nil;
}

int parseether(uchar *eaddr, char *str)
{
	return -1;
}

void genrandom(uchar *buf, int nbytes)
{
}

int
readn(int fd, char *buf, int bufsiz)
{
	int off;
	int r;

	off = 0;
	while(off < bufsiz){
		r = read(fd, buf + off, bufsiz - off);
		if(r < 0)
			return r;
		if(r == 0)
			break;
		off += r;
	}

	return off;
}

char*
strecpy(char *s1, char *es1, char *s2)
{
	while(s1 < es1){
		*s1++ = *s2++;
		if(*s2 == '\0')
			break;
	}
	return s1;
}

int
chantodepth(int n)
{
	return 0;
}

int
main(int argc, char *argv[])
{
	extern void threadmain(int argc, char *argv[]);
	threadmain(argc, argv);
	return 0;
}

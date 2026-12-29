#include <string.h>
#include <time.h>
#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>

#define open p9_open
#define mmap p9_mmap

#define OREAD O_RDONLY
#define ORDWR O_RDWR

#define	nelem(x)	(sizeof(x)/sizeof((x)[0]))

int open(char *file, int omode);
void sysfatal(char *fmt, ...);
#define snprint(buf, sz, ...) snprintf(buf, sz, __VA_ARGS__)
#define fprint(fd, ...) fprintf(stderr, __VA_ARGS__)
#define werrstr(...) fprintf(stderr, __VA_ARGS__)
int dial(char *addr, char *local, char *dir, int *cfdp);
char* netmkaddr(char *addr, char *defnet, char *defsrv);
int parseether(uchar *eaddr, char *str);
void genrandom(uchar *buf, int nbytes);
#define seek lseek
int readn(int fd, char *buf, int bufsiz);
char* strecpy(char *s, char *t, char *v);
int chantodepth(int n);

extern char *argv0;
#define	ARGBEGIN	for((argv0||(argv0=*argv)),argv++,argc--;\
			    argv[0] && argv[0][0]=='-' && argv[0][1];\
			    argc--, argv++) {\
				char *_args, *_argt;\
				int _argc;\
				_args = &argv[0][1];\
				if(_args[0]=='-' && _args[1]==0){\
					argc--; argv++; break;\
				}\
				_argc = 0;\
				while(*_args && (_argc=(int)*_args++))\
				switch(_argc)
#define	ARGEND		SET(_argt);USED(_argt,_argc,_args);}USED(argv, argc);
#define	ARGF()		(_argt=_args, _args="",\
				(*_argt? _argt: argv[1]? (argc--, *++argv): 0))
#define	EARGF(x)	(_argt=_args, _args="",\
				(*_argt? _argt: argv[1]? (argc--, *++argv): ((x), abort(), (char*)0)))

#define	ARGC()		_argc

/* SQLon - load a fixture .sql file into a server, one batch per GO line.
 *
 * "Loaded" can only honestly mean "every batch was accepted": a script reporting
 * no error while half its batches were never sent is how a suite ends up asserting
 * against a table that does not exist. So the batch count is printed, and a nonzero
 * exit status means something here was refused.
 *
 * Usage: sqlsrv_load <file.sql> <host> <password>
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sybfront.h>
#include <sybdb.h>
#include <syberror.h>

static int fails = 0;
static int eh(DBPROCESS*p,int sev,int d,int o,char*a,char*b){(void)p;(void)o;(void)b;
    fprintf(stderr,"  ERR dberr=%d sev=%d %s\n",d,sev,a?a:""); fails++; return 2; }
static int mh(DBPROCESS*p,DBINT n,int st,int sev,char*t,char*s,char*sp,int l){(void)p;(void)s;(void)sp;
    if(sev>1) fprintf(stderr,"  MSG no=%d sev=%d line=%d %s\n",(int)n,sev,l,t?t:"");
    return 2;
}

int main(int argc,char**argv){
    FILE* f=fopen(argv[1],"rb"); if(!f){ perror("open"); return 1; }
    fseek(f,0,SEEK_END); long n=ftell(f); fseek(f,0,SEEK_SET);
    char* all=malloc((size_t)n+1); if(fread(all,1,(size_t)n,f)!=(size_t)n){ printf("short read\n"); return 1; }
    all[n]=0; fclose(f);

    dbinit(); dberrhandle(eh); dbmsghandle(mh);
    LOGINREC* lg=dblogin(); DBSETLAPP(lg,"sqloload"); DBSETLUSER(lg,"sa"); DBSETLPWD(lg,argv[3]);
    DBSETLDBNAME(lg,"teste");
    DBPROCESS* hp=dbopen(lg,argv[2]); dbloginfree(lg);
    if(!hp){ printf("NO CONNECTION\n"); return 1; }

    char* p=all, *batchStart=all; int nb=0;
    while(p){
        char* nl = strchr(p, '\n');
        char* a = p, *b = nl ? nl : all+n;
        while(a<b && (*a==' '||*a=='\t'||*a=='\r')) a++;
        while(b>a && (b[-1]==' '||b[-1]=='\t'||b[-1]=='\r')) b--;
        if(b-a==2 && (a[0]=='G'||a[0]=='g') && (a[1]=='O'||a[1]=='o')){
            size_t len = (size_t)(a - batchStart);
            if(len){
                char* batch = malloc(len+1);
                memcpy(batch, batchStart, len); batch[len]=0;
                if(dbcmd(hp,batch)==FAIL || dbsqlexec(hp)==FAIL){
                    printf("  batch %d FAILED: %.70s\n", nb, batch); fails++;
                }
                while(dbresults(hp)!=NO_MORE_RESULTS) {}
                free(batch); nb++;
            }
            batchStart = nl ? nl+1 : all+n;
        }
        p = nl ? nl+1 : NULL;
    }
    printf("  %d batches, %d failures\n", nb, fails);
    dbclose(hp);
    return fails ? 1 : 0;
}

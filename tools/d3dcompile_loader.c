/*
  d3dcompile_loader.c - the little D3DCompile caller tools/gen_dxbc_local.py
  runs under wine: it loads a native d3dcompiler_XX.dll (the FXC compiler,
  e.g. d3dcompiler_43.dll from the DirectX June 2010 redist - wine's own
  built-in d3dcompiler is a stub that returns empty blobs), compiles one
  shader and writes the DXBC blob to a file.

  usage: loader.exe <src.hlsl> <target> <entry> <out.cso> [NAME=VAL ...]

  Build (cross, no VM needed):
    x86_64-w64-mingw32-gcc -O2 -o loader.exe d3dcompile_loader.c -static
  The DLL to load comes from the DXCDLL environment variable
  (default: d3dcompiler_47.dll); with wine, pair it with
  WINEDLLOVERRIDES="d3dcompiler_43=n" so the native DLL wins over the
  built-in stub. Same credential-free, env-only contract as gen_dxbc.py.

  ID3DBlob vtable: IUnknown {QI=0, AddRef=1, Release=2}, then
  ID3DBlob {GetBufferPointer=3 (returns void*), GetBufferSize=4 (returns
  UINT)} - the same raw-vtable read the VM route's PowerShell does through
  IntPtr delegates, because the blob objects refuse a typed COM cast.

  License: zlib/libpng. (c) 2026 André Barata.
*/
#include <windows.h>
#include <stdio.h>
#include <string.h>

typedef struct { const char *Name; const char *Definition; } D3D_SHADER_MACRO;
typedef struct ID3DBlob ID3DBlob;
typedef HRESULT(WINAPI *pfnD3DCompile)(const void*, SIZE_T, const char*,
    const D3D_SHADER_MACRO*, ID3DBlob*, const char*, const char*,
    UINT, UINT, ID3DBlob**, ID3DBlob**);
typedef void*    (*pfnGetBuf)(ID3DBlob*);
typedef unsigned (*pfnGetSize)(ID3DBlob*);

static void* blob_ptr(ID3DBlob* b){ void** vt=*(void***)b; return ((pfnGetBuf)vt[3])(b); }
static unsigned blob_size(ID3DBlob* b){ void** vt=*(void***)b; return ((pfnGetSize)vt[4])(b); }

int main(int argc, char** argv){
    if(argc<5){fprintf(stderr,"usage: loader src.hlsl target entry out.cso [NAME=VAL...]\n");return 2;}
    FILE* f=fopen(argv[1],"rb"); if(!f){fprintf(stderr,"no src\n");return 2;}
    static char src[1<<20]; size_t n=fread(src,1,sizeof src,f); fclose(f);
    const char* dll=getenv("DXCDLL"); if(!dll) dll="d3dcompiler_47.dll";
    HMODULE h=LoadLibraryA(dll);
    if(!h){fprintf(stderr,"LoadLibrary(%s) failed %lu\n",dll,GetLastError());return 2;}
    char path[MAX_PATH]; GetModuleFileNameA(h,path,MAX_PATH);
    fprintf(stderr,"using %s\n",path);
    pfnD3DCompile c=(pfnD3DCompile)GetProcAddress(h,"D3DCompile");
    if(!c){fprintf(stderr,"D3DCompile missing\n");return 2;}
    /* D3D_SHADER_MACRO arrays are NULL-terminated */
    D3D_SHADER_MACRO macros[32]; int mi=0;
    for(int i=5;i<argc&&mi<30;i++){ char* eq=strchr(argv[i],'='); if(!eq)continue;
        char* nm=malloc(eq-argv[i]+1); memcpy(nm,argv[i],eq-argv[i]); nm[eq-argv[i]]=0;
        macros[mi].Name=nm; macros[mi].Definition=eq+1; mi++; }
    macros[mi].Name=NULL; macros[mi].Definition=NULL;
    ID3DBlob* blob=NULL; ID3DBlob* err=NULL;
    HRESULT hr=c(src,n,NULL,macros,NULL,argv[3],argv[2],0,0,&blob,&err);
    if(hr<0){ if(err)fprintf(stderr,"D3DCompile hr=0x%08lx: %s\n",(unsigned long)hr,(char*)blob_ptr(err));
        else fprintf(stderr,"D3DCompile hr=0x%08lx\n",(unsigned long)hr); return 1; }
    void* p=blob_ptr(blob); unsigned sz=blob_size(blob);
    if(!p||!sz){fprintf(stderr,"empty blob\n");return 1;}
    f=fopen(argv[4],"wb"); fwrite(p,1,sz,f); fclose(f);
    printf("OK %s %u bytes\n",argv[4],sz);
    return 0;
}
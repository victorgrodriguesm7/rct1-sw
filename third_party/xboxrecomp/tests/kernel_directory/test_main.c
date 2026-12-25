#include "../../src/kernel/kernel_file.c"
/* Include the file backend to inspect its private enumeration ownership. */
#include "xbox_memory_layout.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef void (*guest_fn)(void);
extern guest_fn recomp_lookup_kernel(uint32_t);
extern RECOMP_TLS uint32_t g_eax, g_esp;
extern ptrdiff_t g_xbox_mem_offset;
void *recomp_lookup(ULONG a) { (void)a; abort(); }
void *recomp_lookup_manual(ULONG a) { (void)a; abort(); }
static uint8_t *mem;
static guest_fn query, close_guest, map_status;
/* A live search, on either backend. The two DIR_CONTEXTs in kernel_file.c
 * do not share field names -- Windows keeps a FindFirstFile HANDLE, POSIX a
 * DIR* -- but "this slot is in use" is the same question. */
static unsigned active_searches(void) {
    unsigned count = 0;
    for (unsigned i = 0; i < MAX_DIR_CONTEXTS; i++)
#if defined(_WIN32)
        if (s_dir_contexts[i].find_handle
                && s_dir_contexts[i].find_handle != INVALID_HANDLE_VALUE)
#else
        if (s_dir_contexts[i].dir != NULL)
#endif
            count++;
    return count;
}
static int guest_close(HANDLE h) {
    uint32_t *sp = (uint32_t *)(mem + 0x20000);
    sp[0] = 0xBEEF0001; sp[1] = (uint32_t)(uintptr_t)h;
    g_esp = 0x20000;
    close_guest=recomp_lookup_kernel(*(uint32_t *)(mem+0x10004));
    close_guest();
    return g_eax == 0 && g_esp == 0x20008;
}
static HANDLE guest_open(void) {
    uint32_t *sp=(uint32_t *)(mem+0x20000);
    memset(sp,0,64);
    *(uint32_t *)(mem+0x40000)=0;
    *(uint32_t *)(mem+0x40004)=0x40100;
    *(uint32_t *)(mem+0x40008)=0;
    memcpy(mem+0x40200,"D:\\",4);
    *(uint16_t *)(mem+0x40100)=3;
    *(uint16_t *)(mem+0x40102)=4;
    *(uint32_t *)(mem+0x40104)=0x40200;
    sp[0]=0xBEEF0001; sp[1]=0x40500; sp[2]=1; sp[3]=0x40000;
    sp[4]=0x40600; sp[5]=7; sp[6]=1;
    g_esp=0x20000;
    recomp_lookup_kernel(*(uint32_t *)(mem+0x1000C))();
    if(g_eax || g_esp!=0x2001C) return INVALID_HANDLE_VALUE;
    return (HANDLE)(uintptr_t)*(uint32_t *)(mem+0x40500);
}
static int check_status_mapping(uint32_t status, uint32_t error) {
    uint32_t *sp = (uint32_t *)(mem + 0x20000);
    sp[0] = 0xBEEF0001; sp[1] = status;
    g_esp = 0x20000;
    map_status=recomp_lookup_kernel(*(uint32_t *)(mem+0x10008));
    map_status();
    return g_eax == error && g_esp == 0x20008;
}
static int invoke(HANDLE h, const char *pattern, unsigned restart, unsigned klass) {
    uint32_t *sp=(uint32_t *)(mem+0x20000);
    memset(sp,0,64); sp[0]=0xBEEF0001;
    sp[1]=(uint32_t)(uintptr_t)h; sp[5]=0x30000; sp[6]=0x31000;
    sp[7]=512; sp[8]=klass; sp[9]=pattern?0x32000:0; sp[10]=restart;
    if(pattern) {
        *(uint16_t *)(mem+0x32000)=(uint16_t)strlen(pattern);
        *(uint16_t *)(mem+0x32002)=(uint16_t)strlen(pattern)+1;
        *(uint32_t *)(mem+0x32004)=0x32100;
        strcpy((char *)mem+0x32100,pattern);
    }
    memset(mem+0x30000,0xCC,8); memset(mem+0x31000,0xCC,512);
    g_esp=0x20000;
    query=recomp_lookup_kernel(*(uint32_t *)(mem+0x10000));
    query();
    if(g_esp!=0x2002C) { fprintf(stderr,"FAIL directory query stack: %08X expected 0002002C\n",g_esp); return 0; }
    if(*(uint32_t *)(mem+0x30000)!=g_eax) { puts("FAIL I/O status differs"); return 0; }
    return 1;
}
static int check_retail_handles(void) {
    HANDLE first = guest_open();
    HANDLE second = guest_open();
    HANDLE third = guest_open();
    /* Slot 4 is occupied by the boot thread. Retail file opens consume the
     * next slot, and closes push their slots onto a LIFO free list. */
    int ok = (uintptr_t)first == 8 && (uintptr_t)second == 12 &&
             (uintptr_t)third == 16;
    if (first != INVALID_HANDLE_VALUE)
        ok = guest_close(first) && ok;
    if (third != INVALID_HANDLE_VALUE)
        ok = guest_close(third) && ok;

    HANDLE newest = guest_open();
    HANDLE oldest = guest_open();
    ok = ok && newest == third && oldest == first &&
         invoke(newest, "Save*", 1, 1) && g_eax == 0 &&
         active_searches() == 1;
    if (newest != INVALID_HANDLE_VALUE)
        ok = guest_close(newest) && ok && active_searches() == 0;
    if (oldest != INVALID_HANDLE_VALUE)
        ok = guest_close(oldest) && ok;
    if (second != INVALID_HANDLE_VALUE)
        ok = guest_close(second) && ok;
    puts(ok ? "PASS: retail handle spacing, LIFO reuse and directory close"
            : "FAIL: retail handle spacing, LIFO reuse or directory close");
    return ok;
}

int main(int argc, char **argv) {
    char root[MAX_PATH], path[MAX_PATH];
    GetTempPathA(MAX_PATH,root); sprintf(path,"%sxml1-dir-test-%lu",root,GetCurrentProcessId());
    if(!CreateDirectoryA(path,NULL)) return 10;
    char child[MAX_PATH]; sprintf(child,"%s\\SaveSlot",path); CreateDirectoryA(child,NULL);
    HANDLE h=CreateFileA(path,FILE_LIST_DIRECTORY,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,NULL);
    if(h==INVALID_HANDLE_VALUE||(uintptr_t)h>UINT32_MAX) return 11;
    mem=VirtualAlloc(NULL,16*1024*1024,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE); if(!mem) return 12;
    g_xbox_mem_offset=(ptrdiff_t)mem;
    *(uint32_t *)(mem+0x10000)=0x800000CF;
    *(uint32_t *)(mem+0x10004)=0x800000BB;
    *(uint32_t *)(mem+0x10008)=0x8000012D;
    *(uint32_t *)(mem+0x1000C)=0x800000CA;
    xbox_path_init(path,NULL);
    xbox_kernel_set_thunk_address(0x10000,4); xbox_kernel_bridge_init();
    query=recomp_lookup_kernel(*(uint32_t *)(mem+0x10000));
    close_guest=recomp_lookup_kernel(*(uint32_t *)(mem+0x10004));
    map_status=recomp_lookup_kernel(*(uint32_t *)(mem+0x10008));
    if (argc == 2 && strcmp(argv[1], "--retail-handles") == 0) {
        CloseHandle(h);
        int ok = check_retail_handles();
        RemoveDirectoryA(child);
        RemoveDirectoryA(path);
        VirtualFree(mem, 0, MEM_RELEASE);
        return ok ? 0 : 1;
    }
    int ok=invoke(h,"Save*",1,1);
    XBOX_FILE_DIRECTORY_INFORMATION *e=(void *)(mem+0x31000);
    if(ok && (g_eax || e->FileNameLength!=8 || memcmp(e->FileName,"SaveSlot",8) || !(e->FileAttributes&16))) {
        fprintf(stderr,"FAIL filtered directory: status=%08X length=%lu\n",g_eax,e->FileNameLength); ok=0;
    }
    if(ok) ok=invoke(h,NULL,0,1) && g_eax==0x80000006u;
    if(ok) ok=invoke(h,"Save*",1,1) && g_eax==0;
    if(ok) ok=invoke(h,"*",1,1) && g_eax==0 && e->FileNameLength==8 && !memcmp(e->FileName,"SaveSlot",8);
    if(ok) ok=invoke(h,"*",1,2) && g_eax==0xC0000003u;
    if(ok) ok=check_status_mapping(0x80000006u,18) && check_status_mapping(0,0)
        && check_status_mapping(0xC0000008u,6);
    if(ok) ok=active_searches()==1 && xbox_NtClose(h)==STATUS_SUCCESS && active_searches()==0;
    else xbox_NtClose(h);
    /* Guest NtClose consumes a tagged table token, not a raw Windows handle.
     * Open through ordinal 202 so this exercises the real bridge contract. */
    for(unsigned round=0;ok && round<MAX_DIR_CONTEXTS+8;round++) {
        h=guest_open();
        if(h==INVALID_HANDLE_VALUE) {ok=0;break;}
        ok=invoke(h,"Save*",0,1) && g_eax==0 && active_searches()==1;
        if(!ok) fprintf(stderr,"FAIL guest open round %u: status=%08X searches=%u\n",round,g_eax,active_searches());
        ok=guest_close(h) && ok && active_searches()==0;
        if(!ok) fprintf(stderr,"FAIL guest close round %u: searches=%u\n",round,active_searches());
    }
    for(unsigned round=0;ok && round<MAX_DIR_CONTEXTS+8;round++) {
        h=CreateFileA(path,FILE_LIST_DIRECTORY,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
            NULL,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,NULL);
        if(h==INVALID_HANDLE_VALUE) {ok=0;break;}
        ok=invoke(h,"Save*",0,1) && g_eax==0 && active_searches()==1;
        ok=xbox_NtClose(h)==STATUS_SUCCESS && ok && active_searches()==0;
        if(!ok) fprintf(stderr,"FAIL direct close round %u: searches=%u\n",round,active_searches());
    }
    h=guest_open();
    if(ok) ok=invoke(h,"Save*",1,1) && g_eax==0
        && invoke(h,NULL,0,1) && g_eax==0x80000006u;
    if(h!=INVALID_HANDLE_VALUE) guest_close(h);
    h=guest_open();
    if(ok) ok=active_searches()==0 && invoke(h,"Save*",0,1) && g_eax==0;
    if(h!=INVALID_HANDLE_VALUE) guest_close(h);
#if defined(_WIN32)
    if (ok) {
        const uint64_t volume_time = 130000000000000000ULL;
        char file[MAX_PATH];
        snprintf(file, sizeof file, "%s\\MediaFile", path);
        HANDLE media = CreateFileA(file, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                                   FILE_ATTRIBUTE_ARCHIVE, NULL);
        ok = media != INVALID_HANDLE_VALUE;
        if (ok)
            CloseHandle(media);
        h = ok ? guest_open() : INVALID_HANDLE_VALUE;
        ok = ok && h != INVALID_HANDLE_VALUE &&
             xbox_SetDiscDirectoryMetadata(path, volume_time) &&
             invoke(h, "MediaFile", 1, 1) && g_eax == 0 &&
             e->FileAttributes == XBOX_FILE_ATTRIBUTE_READONLY &&
             (uint64_t)e->CreationTime.QuadPart == volume_time &&
             (uint64_t)e->LastAccessTime.QuadPart == volume_time &&
             (uint64_t)e->LastWriteTime.QuadPart == volume_time &&
             (uint64_t)e->ChangeTime.QuadPart == volume_time;
        if (h != INVALID_HANDLE_VALUE)
            ok = guest_close(h) && ok;
        /* Also verify NtQueryInformationFile (Basic + NetworkOpen) returns XDVDFS
         * read-only/timestamp metadata and NtSetInformationFile propagates FileAttributes. */
        if (ok) {
            HANDLE mf = CreateFileA(file, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
            XBOX_IO_STATUS_BLOCK iosb;
            XBOX_FILE_BASIC_INFORMATION fbi;
            XBOX_FILE_NETWORK_OPEN_INFORMATION fnoi;
            memset(&fbi, 0, sizeof fbi);
            memset(&fnoi, 0, sizeof fnoi);
            ok = mf != INVALID_HANDLE_VALUE &&
                 xbox_NtQueryInformationFile(mf, &iosb, &fbi, sizeof fbi, XboxFileBasicInformation) == STATUS_SUCCESS &&
                 fbi.FileAttributes == XBOX_FILE_ATTRIBUTE_READONLY &&
                 (uint64_t)fbi.LastWriteTime.QuadPart == volume_time &&
                 xbox_NtQueryInformationFile(mf, &iosb, &fnoi, sizeof fnoi, XboxFileNetworkOpenInformation) == STATUS_SUCCESS &&
                 fnoi.FileAttributes == XBOX_FILE_ATTRIBUTE_READONLY &&
                 (uint64_t)fnoi.LastWriteTime.QuadPart == volume_time;
            if (mf != INVALID_HANDLE_VALUE)
                CloseHandle(mf);
            char copy_file[MAX_PATH];
            snprintf(copy_file, sizeof copy_file, "%s\\CopyTarget", root);
            HANDLE cf = ok ? CreateFileA(copy_file, GENERIC_WRITE | FILE_WRITE_ATTRIBUTES, 0, NULL,
                                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL) : INVALID_HANDLE_VALUE;
            if (ok && cf != INVALID_HANDLE_VALUE) {
                XBOX_FILE_BASIC_INFORMATION set_bi;
                memset(&set_bi, 0, sizeof set_bi);
                set_bi.FileAttributes = XBOX_FILE_ATTRIBUTE_READONLY;
                ok = xbox_NtSetInformationFile(cf, &iosb, &set_bi, sizeof set_bi, XboxFileBasicInformation) == STATUS_SUCCESS;
                CloseHandle(cf);
                ok = ok && (GetFileAttributesA(copy_file) & FILE_ATTRIBUTE_READONLY) != 0;
                SetFileAttributesA(copy_file, FILE_ATTRIBUTE_NORMAL);
                DeleteFileA(copy_file);
            } else {
                ok = 0;
            }
        }
        DeleteFileA(file);
        puts(ok ? "PASS: XDVDFS directory and file metadata" : "FAIL: XDVDFS directory and file metadata");
    }
#endif
    RemoveDirectoryA(child); RemoveDirectoryA(path); VirtualFree(mem,0,MEM_RELEASE);
    if(!ok) return 1;
    puts("PASS: directory ABI/filter/restart/status, guest/direct close, 144 slot-reuse cycles and fresh searches"); return 0;
}


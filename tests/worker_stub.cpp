#include <cstdio>
#include <cstring>
#include <windows.h>

// Built only in the isolated test directory. Implements the line protocol but
// never loads Lua, opens a project or communicates with a Resolve instance.
int main(){
    if(GetFileAttributesW(L"test-only") == INVALID_FILE_ATTRIBUTES)return 3;
    char line[1024];
    while(std::fgets(line,sizeof(line),stdin)){
        auto *field=std::strchr(line,'\t');
        if(!field)break;
        *field++='\0';
        FILE *record=nullptr;
        if(fopen_s(&record,"requests.txt","ab")!=0)return 2;
        std::fputc(field[0],record);std::fclose(record);
        if(field[0]=='I'){
            if(GetFileAttributesW(L"stall")!=INVALID_FILE_ATTRIBUTES)Sleep(50000);
            const char *key=GetFileAttributesW(L"foreign")!=INVALID_FILE_ATTRIBUTES?"second/timeline":
                            GetFileAttributesW(L"blank")!=INVALID_FILE_ATTRIBUTES?"test/blank":
                            GetFileAttributesW(L"other")!=INVALID_FILE_ATTRIBUTES?"test/other":"test/timeline";
            if(GetFileAttributesW(L"delay")!=INVALID_FILE_ATTRIBUTES){
                FILE *ready=nullptr;
                if(fopen_s(&ready,"captured","wb")!=0)return 4;
                std::fputc('1',ready);std::fclose(ready);
                Sleep(350);
            }
            const char *name=std::strcmp(key,"test/other")==0?"42":
                             std::strcmp(key,"test/blank")==0?"456d707479":
                             (GetFileAttributesW(L"renamed")!=INVALID_FILE_ATTRIBUTES?"52656e616d6564":"41");
            std::printf("TA1\t%s\tOK\t%s\t216000\t24000\t60\t01:00:00:00\t01:00:00:00",line,key);
            if(std::strstr(field,"\ttitle"))std::printf("\t%s",name);
            std::putchar('\n');
        }else if(field[0]=='J'){
            // Allow the editor test to enqueue another command before this
            // response, without relying on the scheduling of the Qt event loop.
            for(int i=0;i<500 && GetFileAttributesW(L"hold-jump")!=INVALID_FILE_ATTRIBUTES;++i)Sleep(10);
            for(int i=0;i<3;++i){
                field=std::strchr(field,'\t');
                if(!field)return 5;
                ++field;
            }
            auto *end=std::strchr(field,'\t');
            if(!end)return 5;
            *end='\0';
            std::printf("TA1\t%s\tOK\t%s\n",line,field);
        }else std::printf("TA1\t%s\tERR\tapi\n",line);
        std::fflush(stdout);
    }
    return 0;
}

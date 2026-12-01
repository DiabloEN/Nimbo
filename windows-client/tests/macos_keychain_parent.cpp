// Standalone signed QA parent for the immutable helper. It uses only the helper's
// isolated qa service and stores an HMAC proof, never the key. Build two variants
// with different QA_BUILD_VERSION and sign both as com.nimbo.desktop.
#include <CommonCrypto/CommonHMAC.h>
#include <array>
#include <cstdio>
#include <cstring>
#include <cerrno>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#ifndef QA_BUILD_VERSION
#define QA_BUILD_VERSION 1
#endif
int main(int argc,char** argv){
    if(argc!=4)return 2;
    int channel[2];if(pipe(channel))return 2;
    const pid_t child=fork();
    if(child<0)return 2;
    if(!child){
        close(channel[0]);dup2(channel[1],STDOUT_FILENO);close(channel[1]);
        execl(argv[1],argv[1],argv[2],nullptr);_exit(127);
    }
    close(channel[1]);std::array<unsigned char,33> bytes{};size_t count=0;
    while(count<bytes.size()){
        const auto n=read(channel[0],bytes.data()+count,bytes.size()-count);
        if(n<0&&errno==EINTR)continue;
        if(n<=0)break;
        count+=size_t(n);
    }
    close(channel[0]);int status=0;waitpid(child,&status,0);
    if(!WIFEXITED(status)||WEXITSTATUS(status)){
        std::printf("build=%d helper rejected request (status=%d)\n",QA_BUILD_VERSION,WIFEXITED(status)?WEXITSTATUS(status):-1);return 1;
    }
    if(!std::strcmp(argv[2],"qa-delete")){std::puts("PASS: deleted synthetic helper key");return 0;}
    if(count!=32)return 3;
    std::array<unsigned char,32> proof{};
    constexpr char challenge[]="Nimbo synthetic rebuild proof";
    CCHmac(kCCHmacAlgSHA256,bytes.data(),32,challenge,sizeof(challenge)-1,proof.data());
    volatile auto* ptr=bytes.data();for(size_t i=0;i<bytes.size();++i)ptr[i]=0;
    if(!std::strcmp(argv[2],"qa-create")){
        const int file=open(argv[3],O_CREAT|O_TRUNC|O_WRONLY,0600);if(file<0)return 4;
        const auto written=write(file,proof.data(),proof.size());close(file);
        if(written!=32)return 4;
        std::printf("PASS: build=%d stored synthetic HMAC proof\n",QA_BUILD_VERSION);return 0;
    }
    std::array<unsigned char,32> previous{};
    const int file=open(argv[3],O_RDONLY);if(file<0)return 4;
    const auto length=read(file,previous.data(),previous.size());close(file);
    if(length!=32 || previous!=proof)return 5;
    std::printf("PASS: build=%d reopened identical helper key\n",QA_BUILD_VERSION);return 0;
}

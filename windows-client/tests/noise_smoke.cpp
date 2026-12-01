#include "noise.h"
#include <cmath>
#include <iostream>
#include <vector>

int main(){
    try{
        for(bool gtcrn:{false,true})for(int cycle=0;cycle<5;++cycle){
            VoiceDenoiser denoiser(gtcrn);
            long long energy=0;
            for(int block=0;block<100;++block){
                std::vector<int16_t> pcm(480);
                for(int i=0;i<480;++i)pcm[i]=int16_t(6000*std::sin((block*480+i)*2*3.141592653589793*220/48000));
                denoiser.filter(pcm);
                if(pcm.size()!=480)return 2;
                for(auto sample:pcm)energy+=std::abs(int(sample));
            }
            if(!energy)return 3;
            std::cout<<(gtcrn?"GTCRN":"RNNoise")<<" cycle="<<cycle+1<<" output_energy="<<energy<<'\n';
        }
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}

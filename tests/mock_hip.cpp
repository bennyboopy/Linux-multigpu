#include <cstdio>
// Synthetic ABI fixture; never represents a physical GPU.
extern "C" int hipGetDeviceCount(int* n){*n=3;return 0;}
extern "C" int hipDeviceGetPCIBusId(char* id,int len,int device){
    if(device==2)return 1;
    std::snprintf(id,len,"0000:0%d:00.0",device+2);return 0;
}
extern "C" int hipDeviceCanAccessPeer(int* value,int a,int b){
    if(a==2 || b==2)return 1;
    *value=a==0 && b==1;return 0;
}

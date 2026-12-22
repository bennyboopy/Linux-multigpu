#include "fabric/fabric.hpp"
#include "fabric/benchmark.hpp"
#include "fabric/allocator.hpp"
#include "fabric/async.hpp"
#include <iostream>
#include <string_view>
int main(int argc,char** argv){
    bool json=false,hip=true,fixture=false;std::filesystem::path root="/sys/bus/pci/devices";
    auto usage=[](){std::cout<<"Usage: fabricctl scan [--json] [--no-hip] [--fixture-pci DIRECTORY]\n       fabricctl bench [--src N] [--dst N] [--mode both|staged|peer] [--sizes BYTES,...] [--iterations N] [--reverse] [--json]\n       fabricctl alloc --bytes N [--devices N,N] [--reserve N] [--commit] [--json]\n       fabricctl async --src N --dst N --bytes N [--chunk N] [--slots N] [--mode staged|peer|both] [--json]\n       fabricctl --version | --help\n";};
    if(argc==2 && std::string_view(argv[1])=="--version"){std::cout<<"0.4.0\n";return 0;}
    if(argc==2 && std::string_view(argv[1])=="--help"){usage();return 0;}
    if(argc>=2 && std::string_view(argv[1])=="async")return fabric::async_cli(argc,argv);
    if(argc>=2 && std::string_view(argv[1])=="alloc")return fabric::allocation_cli(argc,argv);
    if(argc>=2 && std::string_view(argv[1])=="bench")return fabric::benchmark_cli(argc,argv);
    if(argc<2 || std::string_view(argv[1])!="scan"){usage();return 2;}
    for(int i=2;i<argc;++i){
        std::string_view a=argv[i];
        if(a=="--json")json=true;
        else if(a=="--no-hip")hip=false;
        else if(a=="--fixture-pci" && i+1<argc){root=argv[++i];fixture=true;}
        else {std::cerr<<"Invalid option: "<<a<<'\n';return 2;}
    }
    try{
        fabric::Report r;r.simulated=fixture;
        r.vulkan=fixture?fabric::Vulkan{"disabled for fixture",{}}:fabric::probe_vulkan();
        try {r.pci=fabric::scan_pci(root); r.pci_status="ok";}
        catch(const std::filesystem::filesystem_error& e){if(fixture)throw; r.pci_status=e.what();}
        r.hip=fixture||!hip?fabric::Hip{"disabled",{}, {}}:fabric::probe_hip();
        std::cout<<(json?fabric::json(r):fabric::human(r));return 0;
    }catch(const std::exception& e){std::cerr<<"fabricctl: "<<e.what()<<'\n';return 1;}
}

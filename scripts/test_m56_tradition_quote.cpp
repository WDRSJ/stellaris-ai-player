// Offline pricing evidence and read-only verification of the installed call sites.
#include "domains/tradition_quote.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>
namespace tq=ai_player::tradition_quote;
using J=tq::J;
static unsigned checks;
#define EXPECT(x) do {++checks; if(!(x))throw std::runtime_error(#x);}while(false)
int main(int argc,char** argv)try{
    const J funds={{"unity",1669687831LL},{"energy",825000LL}};
    const auto enough=tq::Amounts(funds,{{"unity",1669687831LL}});
    EXPECT(enough.at("can_cover_price")==true);
    EXPECT(enough.at("deficit_raw").empty());
    EXPECT(enough.at("cost_raw").at("unity")=="1669687831");
    EXPECT(enough.at("cost").at("unity")==16696.87831);
    const auto missing=tq::Amounts(funds,{{"energy",825001LL},{"unity",1770000000LL}});
    EXPECT(missing.at("can_cover_price")==false);
    EXPECT(missing.at("deficit_raw").at("energy")=="1");
    EXPECT(missing.at("deficit").at("unity")==1003.12169);
    EXPECT(tq::Amounts(funds,{{"unity",-1}}).is_null());
    EXPECT(tq::Amounts(funds,{{"unity",0}}).is_null());
    EXPECT(tq::Amounts(funds,{{"absent",1}}).is_null());
    EXPECT(tq::Amounts({{"unity",INT64_MIN}},{{"unity",1}}).is_null());
    if(argc==1){
        std::cout<<"PASS offline tradition prices and deficits ("<<checks<<"), game profile not checked\n";
        return 0;
    }
    EXPECT(argc==2);
    std::ifstream in(argv[1],std::ios::binary);
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    in.read(reinterpret_cast<char*>(&dos),sizeof(dos));
    in.seekg(dos.e_lfanew);
    in.read(reinterpret_cast<char*>(&nt),sizeof(nt));
    EXPECT(in.good() && nt.FileHeader.TimeDateStamp==sdk::kExeTimestamp);
    std::vector<IMAGE_SECTION_HEADER> sections(nt.FileHeader.NumberOfSections);
    in.read(reinterpret_cast<char*>(sections.data()),sections.size()*sizeof(IMAGE_SECTION_HEADER));
    std::vector<std::uint8_t> bytes(0x796b80);
    for(const auto& s:sections)if(s.SizeOfRawData&&s.VirtualAddress<bytes.size()){
        const auto n=(std::min)(bytes.size()-s.VirtualAddress,std::size_t(s.SizeOfRawData));
        in.seekg(s.PointerToRawData);
        in.read(reinterpret_cast<char*>(bytes.data()+s.VirtualAddress),n);
        EXPECT(in.good());
    }
    const auto base=reinterpret_cast<std::uintptr_t>(bytes.data());
    EXPECT(tq::Profile(base));
    bytes[0x518bf5]^=1;
    EXPECT(!tq::Profile(base));
    std::cout<<"PASS "<<checks<<" tradition price and native profile checks\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}

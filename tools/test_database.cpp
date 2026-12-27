#include "profile.h"
#include <filesystem>
using namespace cfx::profile;
int main(int argc,char** argv) {
    if (argc!=2) return 1;
    std::vector<Profile> profiles;
    DiscoverProfiles({"Profiles"},profiles);
    if (std::string(argv[1])=="none") return profiles.empty()?0:2;
    if (profiles.size()!=1) return 3;
    auto& p=profiles.front();
    if (p.id!=argv[1] || !p.packed || p.packed->empty()) return 4;
    auto values=DefaultProfileValues(p);
    if (values.empty() || !SaveProfileValues(p,values)) return 5;
    std::map<std::string,double> saved;
    if (!LoadProfileValues(p,saved) || saved.empty()) return 6;
    return std::filesystem::exists("Profiles")?7:0;
}

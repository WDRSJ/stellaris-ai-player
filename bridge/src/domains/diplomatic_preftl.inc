// 12B1836 intercepts this contact-page button before AFFAE0. The UI
// follows the recipient's capital colony through DEB860 to its carrier.
// Only report a planet visible on the authorized country's chart.
void Homeworld(const Pair& p,json& row) {
    namespace ent=sdk::ent;
    const auto b=p.base;
    row.update({{"pre_ftl_country_id",p.target},{"homeworld_visible",false},
        {"navigation","pre_ftl_homeworld"},{"currently_available",false},{"availability_state","unavailable"},
        {"reason","homeworld_not_visible"},{"submission_supported",false},{"read_only",true}});
    if(Pointer(b+0xAD29C6)!=0xE901AD2783058D48ULL||Pointer(b+0x12B1836)!=0x0D74000042BDFA81ULL||
       Pointer(b+0x12B1857)!=0xFFE181CA8B24518BULL||Pointer(b+0x12B189A)!=0x078B48FFEA2F61E8ULL||
       Pointer(b+0x1154823)!=0x41000019D8818B44ULL||Pointer(b+0x115486D)!=0x01B841FFC96FEEE8ULL||
       Pointer(b+0x115487E)!=0x5C8B48FF8DF28DE8ULL||!p.Safe())return;
    const auto page=diplomatic_preftl::Directory(b,p.actor,p.country,p.target,0,1);
    if(!page.value("available",false)||!page.contains("rows")||page.at("rows").size()!=1)return;
    row.update(page.at("rows").at(0));
    row.erase("reason");
    row.update({{"currently_available",true},{"availability_state","read_only"}});
}

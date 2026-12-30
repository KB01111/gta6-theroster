#pragma once

#include "core/game_backend.h"

namespace shellco {

int squad_size(const CompanyState&);
MemberRecord* recruit_member(CompanyState&, const PedCandidate&, EntityHandle player,
                            std::span<const EntityHandle> assigned, Seconds game_time);
bool assign_member(CompanyState&, const Catalog&, MemberId, Role, const std::string& property);
bool dispatch_crew(CompanyState&, const Catalog&, Seconds now);
bool dismiss_member(CompanyState&, MemberId);
bool recover_members(CompanyState&, Seconds wall_time);
void mark_downed(CompanyState&, MemberRecord&, Seconds wall_time);
bool valid_member_name(const std::string&);

}

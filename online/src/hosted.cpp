// Hosted OMC1 rooms (rooms/src/omc1.ts). The lobby revision selects one
// immutable offer. Only its signed commit can enter the v4 mesh.
#include "match.hpp"
#include "omc_sign.hpp"
#include <algorithm>

namespace ygonline {
namespace {
using V=json::Value;
constexpr int64_t maxInteger=9007199254740991LL;
std::string str(const V& v,const char* k) { return v.str(k).value_or(""); }
bool hex(const std::string& s,size_t n) {
  return s.size()==n && s.find_first_not_of("0123456789abcdef")==std::string::npos;
}
bool unambiguous(const V& v) {
  std::set<std::string> names;
  for (const auto& [k,value]:v.object)
    if (!names.insert(k).second || !unambiguous(value)) return false;
  return std::all_of(v.array.begin(),v.array.end(),unambiguous);
}
bool samePlayers(const V* players,const std::vector<std::string>& seats,bool ids) {
  if (!players || players->array.size()!=4) return false;
  std::set<std::string> live;
  for (const auto& p:players->array) {
    const auto id=ids?p.string:str(p,"id");
    if (!live.insert(id).second ||
        std::find(seats.begin(),seats.end(),id)==seats.end()) return false;
  }
  return true;
}
bool privateMode(const V& d,const MatchConfig& config) {
  const auto profile=config.profile.empty()?config.slug+"@0":config.profile;
  return d.integer("major",1,1) && d.str("id")==config.selected.id && d.str("pool")==config.selected.pool &&
         d.str(d.get("omcProfile")?"omcProfile":"profile")==profile && d.str("policy")=="void_all" &&
         d.integer("players",4,4) && d.integer("minPeers",4,4) && d.integer("maxPeers",4,4) &&
         d.integer("teams",2,2) && d.integer("queue",0,0) && d.integer("friends",1,1) &&
         (!d.get("shareReplay") || d.flag("shareReplay").has_value()) && d.get("portTeams");
}
} // namespace

bool Match::hostedLobby(const V& f) {
  auto& h=*hosted_;
  const auto revision=f.integer("revision",0,maxInteger);
  if (!revision || *revision<h.revision) return false;
  if (h.retired && *revision==h.revision) return false;
  if (*revision>h.revision) {
    // Rooms retires a claim on seat changes or expiry. Nobody carries a vote forward.
    auto compatibility=std::move(h.compatibility);
    auto superseded=std::move(h.pending);
    h=Hosted{};
    h.compatibility=std::move(compatibility);
    h.superseded=std::move(superseded);
    h.revision=*revision;
    offerDigest_.clear(); offerPeers_.clear(); offerRoster_.clear(); offerPolicy_.clear();
  }
  const auto* participants=f.get("participants");
  if (!participants || participants->array.size()!=4 || !f.get("players") || f.get("players")->array.size()!=4)
    return h.seats.empty() && !f.get("omc1");
  std::vector<std::string> seats(4);
  std::string teams(4,0);
  for (const auto& p:participants->array) {
    const auto slot=p.integer("slot",0,3), team=p.integer("team",0,254);
    const auto id=str(p,"id");
    if (!slot || !team || !seats[*slot].empty() || id.empty() || id.size()>128 || id.find('\0')!=std::string::npos ||
        id!=str(p,"connectionId") || p.flag("cpu")==true || !p.integer("localIndex",0,0) ||
        p.integer("port",0,3)!=slot) return false;
    seats[*slot]=id;
    teams[*slot]=char(*team);
  }
  if (seats[0]!=str(f,"host") || !samePlayers(f.get("players"),seats,false) ||
      std::find(seats.begin(),seats.end(),me_)==seats.end() ||
      (!h.seats.empty() && (seats!=h.seats || teams!=h.teams))) return false;
  h.seats=std::move(seats);
  h.teams=std::move(teams);
  // Away players still own their seats. Rooms cannot start an offer until they return.
  const auto& players=f.get("players")->array;
  if (std::any_of(players.begin(),players.end(),[](const V& p){ return p.flag("away")==true; })) {
    if (h.pending=="omc1-offer") h.superseded=std::exchange(h.pending,{});
    return true;
  }
  const auto* ready=f.get("ready");
  if (h.pending=="ready" && ready && std::any_of(ready->array.begin(),ready->array.end(),
      [this](const V& id){ return id.string==me_; })) h.pending.clear();
  if (me_!=h.seats[0] || f.get("omc1") || f.flag("playing")==true) return true;
  if (h.pending.empty() && h.claim.empty()) {
    h.pending="omc1-offer";
    send(conn_,Object().str("t","omc1-offer").num("revision",h.revision).text());
  } else if (!h.claim.empty() && h.pending.empty() && samePlayers(ready,h.seats,true)) {
    h.pending="begin";
    send(conn_,Object().str("t","begin").num("revision",h.revision).str("claim",h.claim).text());
  }
  return true;
}

bool Match::hostedOffer(const V& f) {
  auto& h=*hosted_;
  const auto claim=str(f,"claim"), encoded=str(f,"offer");
  if (!hex(claim,32) || !f.integer("revision",h.revision,h.revision) ||
      encoded.size()>4*((8192+2)/3) || h.seats.size()!=4) return false;
  if (!h.claim.empty()) return h.claim==claim && h.encoded==encoded;
  const auto bytes=omcDecodeBase64(encoded);
  const auto value=json::parse(bytes);
  if (!value || bytes.size()>8192 || !unambiguous(*value)) return false;
  const auto& o=*value;
  const auto now=loop_.wall()/1000;
  const auto deadline=o.integer("deadline",now+1,maxInteger);
  const auto& mode=active_.selected;
  const auto* d=o.get("declaration");
  const auto* peers=o.get("peers");
  const auto* rows=o.get("rows");
  const auto* ids=o.get("ids");
  const auto* teams=o.get("teams");
  if (!deadline || str(o,"claim")!=claim || str(o,"issuer")!=active_.issuerName ||
      !o.integer("revision",h.revision,h.revision) || str(o,"room")!=friendRoom_ || str(o,"code")!=friendRoom_ ||
      str(o,"queue")!="private" || str(o,"matchId").empty() || str(o,"matchId").size()>128 ||
      str(o,"pool")!=mode.pool || str(o,"compatibility")!=h.compatibility || str(o,"mode")!=mode.id ||
      !o.integer("k",4,4) || !o.integer("min",4,4) || !o.integer("maxLocal",1,1) ||
      !d || !privateMode(*d,active_) ||
      !peers || peers->array.size()!=4 || !rows || rows->array.size()!=4 ||
      !ids || ids->array.size()!=4 || !teams || teams->array.size()!=4 ||
      dump(*d->get("portTeams"))!=dump(*teams) ||
      localSeats_.size()!=1 || localSeats_[0].expiry<uint64_t(now) || findSeed_.size()!=32) return false;
  const int replay=d->flag("shareReplay")==true;
  if (!d->integer("replay",replay,replay)) return false;
  std::string roster{4,4,1,2,4,8}; // four machines, four ports, one mask per machine
  std::map<int,int> teamSizes;
  std::set<std::string> sessions,keys;
  const auto request=json::parse(request_);
  if (!request) return false;
  const auto fp=str(*request,"omc_fingerprint");
  if (!hex(fp,64)) return false;
  for (int i=0;i<4;i++) {
    const auto& p=peers->array[i];
    const auto session=str(p,"session"), key=str(p,"playerKey");
    const auto& row=rows->array[i];
    const auto team=row.integer("team",0,254);
    if (h.seats[i]==me_ && (key!=request->str("omc_player") || session!=request->str("omc_session"))) return false;
    if (str(p,"player")!=h.seats[i] || ids->array[i].string!=h.seats[i] ||
        !hex(session,64) || !sessions.insert(session).second || !hex(key,64) || !keys.insert(key).second ||
        str(p,"fingerprint")!=fp ||
        !row.integer("port",i,i) || !row.integer("peer",i,i) || !row.integer("seat",0,0) ||
        !team || *team!=uint8_t(h.teams[i]) || teams->array[i].type!=V::Type::Number ||
        teams->array[i].number!=*team || ++teamSizes[int(*team)]>2) return false;
    h.playerKeys.push_back(key);
    roster.append({char(i),char(i),0,char(*team)});
  }
  if (teamSizes.size()!=2) return false;
  const auto digest=matchHex(omcSha256(roster));
  if (str(o,"rosterHash")!=digest || str(o,"rosterDigest")!=digest) return false;
  offerPeers_=h.seats;
  offerDigest_=omcSha256(bytes); // Never hash re-serialized JSON.
  offerRoster_=std::move(roster);
  offerPolicy_={0,0,1,char(replay)};
  h.deadline=*deadline;
  h.matchId=str(o,"matchId"); h.claim=claim; h.encoded=encoded;
  h.superseded.clear();
  h.pending="ready";
  send(conn_,Object().str("t","ready").num("revision",h.revision).str("claim",claim).str("offer",encoded)
               .raw("identity",acceptIdentity(claim,mode.id,true)).text());
  return true;
}

// Consume private control frames here. A verified grant falls through to the
// existing direct/relay negotiation, as do its peer messages.
bool Match::hostedFrame(const V& f,const std::string& kind) {
  const auto reject=[this]{ meshAbort(true); return true; };
  if (kind=="welcome" && mode_!="queue" && active_.namedMesh() && active_.selected.players==4 &&
      f.get("room") && f.get("room")->str("queue")=="private") {
    const auto& room=*f.get("room");
    const auto* lobby=room.get("lobby");
    if (hosted_ || mesh_ || !accepted_.empty() || phase_!="room" || friendRoom_.empty() ||
        room.str("code")!=friendRoom_ || room.str("mode")!=active_.selected.id || !room.integer("size",4,4) ||
        !lobby || !lobby->integer("minPlayers",4,4) || !lobby->integer("maxLocalPlayers",1,1) ||
        str(*lobby,"compatibility").rfind(active_.selected.pool+":b",0)!=0) return reject();
    hosted_.emplace().compatibility=str(*lobby,"compatibility");
  }
  if (!hosted_) {
    if (kind=="omc1-offer" || kind=="omc1-commit" || (kind=="start" && f.get("omc1"))) return reject();
    return false;
  }
  auto& h=*hosted_;
  if (kind=="proposal" || kind=="go") return reject();
  if (kind=="command-error" && str(f,"code")=="omc1_admission") {
    // A reset lobby precedes the refusal of the command that expired. Rooms
    // currently sends only its action, so consume that outstanding refusal once.
    if (f.get("revision")) return f.integer("revision",0,h.revision-1) || reject();
    if (h.superseded.empty() || f.str("action")!=h.superseded) return reject();
    h.superseded.clear();
    return true;
  }
  if (kind=="command-error" && str(f,"code")=="omc1_receipt")
    return reject();
  if (kind=="matchVoid" || kind=="result") {
    if (!h.committed || str(f,"matchId")!=h.matchId ||
        (kind=="matchVoid" && (str(f,"room")!=friendRoom_ || !f.integer("rev",h.revision,h.revision)))) return true;
    h.committed=false; // A room verdict is terminal. Never echo it back as a new drop.
    if (kind=="matchVoid" || f.flag("void")==true) meshAbort(false);
    else over(true);
    return true;
  }
  if (h.committed) return kind=="start" || kind=="omc1-commit" || kind=="omc1-offer";
  if (kind=="leave") {
    // A leave can precede the new revision's lobby. Invalidate the vote now.
    h.retired=true;
    return true;
  }
  if (kind=="welcome" || kind=="join" || kind=="back" || kind=="lobby")
    return hostedLobby(f) || reject();
  if (h.retired && (kind=="omc1-offer" || kind=="start" || kind=="omc1-commit")) return reject();
  if (kind=="omc1-offer") return hostedOffer(f) || reject();
  if (kind!="start" && kind!="omc1-commit") return false;
  // The first broadcast carries a per-socket grant in start.omc1. Rooms
  // replays the same grant as a flat omc1-commit on a repeated begin.
  const auto* grant=kind=="start"?f.get("omc1"):&f;
  if (!grant || h.claim.empty() || !unambiguous(*grant) || !grant->integer("revision",h.revision,h.revision) ||
      str(*grant,"claim")!=h.claim || str(*grant,"offer")!=h.encoded ||
      (kind=="start" && (str(f,"matchId")!=h.matchId || !f.integer("revision",h.revision,h.revision) ||
                         !hostedLobby(f))) || !meshCommit(*grant)) return reject();
  h.committed=true;
  h.pending.clear();
  roomAt_=loop_.now();
  return false;
}

void Match::hostedReport(const std::string& receipt,const char* reason) {
  auto& h=*hosted_;
  if (!conn_ || !h.committed || h.reportUntil) return;
  auto msg=Object().str("type",reason?"matchVoid":"matchReceipt").str("room",friendRoom_)
                   .num("rev",h.revision).str("matchId",h.matchId);
  if (reason) msg.str("reason",reason).num("frame",0); // No frame counter in the driver done callback.
  else msg.str("receipt",omcBase64(receipt));
  if (msg.text().size()>16384) return hostedReport({},"admission");
  h.reportUntil=loop_.now()+20000;
  send(conn_,msg.text());
}
} // namespace ygonline

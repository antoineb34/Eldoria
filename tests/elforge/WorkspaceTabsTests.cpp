#include "editor/DocumentPresentation.h"

#include <stdexcept>
#include <string>

using namespace eld::elforge;

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

CacheSelection model(int id) {
    return {.type=CacheTreeNodeType::Model, .label="Model", .key="model/"+std::to_string(id), .fileId=id};
}

void browsingAndEditing() {
    using Kind = DocumentTabKind;
    DocumentTabs tabs;
    for (int id=0; id<200; ++id) tabs.open(model(id), Kind::Browse);
    require(tabs.size()==1 && tabs[0].selection.fileId==199, "Browsing must reuse one tab");
    tabs.open(model(199), Kind::Pinned);
    tabs.open(model(200), Kind::Browse);
    tabs.open(model(199), Kind::Browse);
    require(tabs.size()==2 && tabs[0].kind==Kind::Pinned && tabs[1].selection.fileId==200,
            "Browsing a pinned document must neither unpin it nor displace the preview");
    const CacheSelection npc{.type=CacheTreeNodeType::Npc,.key="npc/9"};
    tabs.open(npc, Kind::Browse);
    tabs.open(npc, Kind::Pinned);
    const CacheSelection linked{.type=CacheTreeNodeType::Model,.key="forge/shared-model/head"};
    tabs.open(linked, Kind::Pinned);
    tabs.open(model(201), Kind::Browse);
    require(tabs.size()==4 && tabs.contains(npc.key) && tabs.contains(linked.key),
            "Links must keep the parent and target in separate tabs");
    auto current = linked;
    tabs.close(0,current);
    require(current.key==linked.key, "Closing a background tab must preserve the active document");
    tabs.close(1,current);
    require(current.key==model(201).key && !tabs.contains(linked.key), "Close must select the adjacent document");
    tabs.open(linked, Kind::Pinned);
    require(tabs.size()==3 && tabs.contains(linked.key), "An explicitly reopened draft has its own tab");
}

void following() {
    using Kind = DocumentTabKind;
    DocumentTabs tabs;
    auto current=model(1);
    tabs.open(current,Kind::Pinned);
    tabs.open(model(2),Kind::Browse);
    tabs.follow(current, model(3));
    tabs.follow(current, model(4));
    require(tabs.size()==3 && tabs[2].kind==Kind::Follow && current.fileId==4,
            "Agent document changes must reuse one follow tab");
    tabs.leaveFollow(current);
    require(tabs.size()==2 && current.fileId==1, "Disconnect should return to the last manual document");
    tabs.follow(current, model(5));
    current=model(2);
    tabs.leaveFollow(current);
    require(tabs.size()==2 && current.fileId==2, "A late disconnect must not change a manual selection");
    tabs.follow(current, model(6));
    tabs.follow(current, model(1));
    require(tabs.size()==2 && tabs[0].kind==Kind::Pinned, "Following an open tab must not duplicate it");
    tabs.leaveFollow(current);
    require(current.fileId==2, "Follow must restore the manual document even when the agent used a pinned tab");
    tabs.follow(current, model(7));
    tabs.close(2,current);
    require(tabs.size()==2 && current.fileId==2, "Closing Follow returns to the user's document");
    tabs.follow(current, model(8));
    tabs.detachFollow();
    tabs.open(current,Kind::Pinned);
    tabs.follow(current,model(9));
    require(tabs.size()==4 && tabs[2].selection.fileId==8 && tabs[2].kind==Kind::Pinned,
            "Taking over must preserve the edited tab across later agent navigation");
    tabs.leaveFollow(current);
    require(current.fileId==8, "Returning after take over must restore the newly pinned document");
    DocumentTabs empty;
    current={};
    empty.follow(current, model(3));
    empty.leaveFollow(current);
    require(current.key.empty() && empty.size()==0, "Without a previous document return to Explorer");
}

void playtests() {
    using Kind = DocumentTabKind;
    DocumentTabs tabs;
    CacheSelection current{.type=CacheTreeNodeType::MapRegion,.label="Launch region",.key="region/123"};
    tabs.open(current,Kind::Browse);
    tabs.openPlaytest(current,1,"Play · melee");
    require(tabs.size()==2 && tabs[0].kind==Kind::Pinned && tabs[1].kind==Kind::Pinned,
            "Opening Play keeps the launch region and pins the new tab");
    require(documentPresentation(current,false,false)==DocumentPresentation::Playtest &&
            playtestId(current.key)==1 && !current.hasSelection(),
            "Playtest tab must choose the play surface without a cache record");
    tabs.openPlaytest(current,UINT64_MAX,"Play · melee");
    require(tabs.size()==3 && playtestId(current.key)==UINT64_MAX,
            "Same-label sessions must have distinct 64-bit identities");
    tabs.openPlaytest(current,1,"Play 1");
    require(tabs.size()==3 && tabs[1].selection.label=="Play 1", "Reopening selects and updates one tab");
    tabs.close(2,current);
    require(playtestId(current.key)==1 && tabs.takeClosedPlaytests()==std::vector<std::uint64_t>{UINT64_MAX},
            "A background playtest closes independently");
    require(tabs.takeClosedPlaytests().empty(), "A session must be released at most once");
    tabs.follow(current,model(7));
    tabs.leaveFollow(current);
    require(playtestId(current.key)==1,"An explicit follow session returns to the original playtest");
    tabs.open(model(8),Kind::Browse);
    require(tabs.size()==3 && tabs.contains("region/123"), "Browsing must never displace the launch document");
    tabs.close(1,current);
    require(current.key==model(8).key && tabs.takeClosedPlaytests()==std::vector<std::uint64_t>{1},
            "Closing a foreground playtest selects the adjacent document");
    tabs.close(1,current);
    require(current.key=="region/123" && tabs.takeClosedPlaytests().empty(),
            "A native document close must not affect playtest lifetimes");
    DocumentTabs empty;
    current={};
    empty.openPlaytest(current,3,"Play 3");
    empty.openPlaytest(current,4,"Play 4");
    empty.close(1,current);
    require(playtestId(current.key)==3,"Closing a second session resumes the older tab");
    empty.close(0,current);
    require(current.key.empty() && empty.size()==0 &&
            empty.takeClosedPlaytests()==std::vector<std::uint64_t>{4,3},
            "Closing all playtest tabs returns to an empty workspace and disposes both sessions");
    require(!playtestId("elforge/playtest/") && !playtestId("elforge/playtest/0x1") &&
            !playtestId("model/1") && !playtestId("elforge/playtest/18446744073709551616"),
            "Malformed keys are never treated as playtests");
}

struct Player {
    double time;
    float rate;
    bool loop, running;
    double sampleMilliseconds() const { return time; }
    float speed() const { return rate; }
    bool isLooping() const { return loop; }
    bool isPlaying() const { return running; }
    void seekMilliseconds(double value) { time=value; }
    void setSpeed(float value) { rate=value; }
    void setLooping(bool value) { loop=value; }
    void setPlaying(bool value) { running=value; }
};
}

int main() {
    browsingAndEditing();
    following();
    playtests();
    const auto saved=DocumentPlayback::capture(Player{379.5,1.25f,false,false});
    Player current{0,1,true,true};
    saved.restore(current);
    require(current.time==379.5 && current.rate==1.25f && !current.loop && !current.running,
            "Restoring playback must keep a paused frame and its playback controls");
}

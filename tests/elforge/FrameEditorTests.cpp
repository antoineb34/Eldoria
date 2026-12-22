#include "explorer/FrameEditor.h"

#include <stdexcept>

using eld::elforge::FrameEditor;
using namespace eld::assets::animation;

static void require(bool condition) {
    if (!condition) throw std::runtime_error("Native frame editor regression");
}

int main() {
    FrameSet set;
    set.skeleton.slots = {{TransformType::Translate, {4,7}}, {TransformType::Scale, {9}}};
    set.frames = {{500, 2, {{0,-3,4,7}}}, {0, 0, {{1,99,122,139}}}};
    FrameEditor editor;
    editor.sync(set, &set.frames[0], 1);
    require(editor.frameId == 500 && editor.delay == 2);
    require(editor.components == std::array{-3,4,7});
    require(editor.transformType == int(TransformType::Translate));
    require(std::string(editor.groups.data()) == "4 7");

    // In-progress fields survive a redraw. Seeking loads the new frame’s
    // delay and channel values, without reverting pending skeleton text.
    editor.delay = 98;
    editor.components[0] = -77;
    editor.groups[0] = '2';
    editor.sync(set, &set.frames[0], 1);
    require(editor.delay == 98 && editor.components[0] == -77);
    editor.sync(set, &set.frames[1], 1);
    require(editor.frameId == 0 && editor.delay == 0);
    require(editor.components == std::array{0,0,0});
    require(editor.transform(set.frames[1]) == nullptr);
    require(std::string(editor.groups.data()) == "2 7");
    editor.selectSlot(set, &set.frames[1], 1);
    require(editor.components == std::array{99,122,139});
    require(editor.transformType == int(TransformType::Scale));
    require(std::string(editor.groups.data()) == "9");
    editor.sync(set, &set.frames[0], 1);
    require(editor.components == std::array{128,128,128});

    // History and remote edits can keep an ID but change all of its data.
    editor.copyFrom = 0;
    set.frames.pop_back();
    set.frames.front().delay = 255;
    set.skeleton.slots.pop_back();
    set.skeleton.slots.front().groups = {8};
    editor.sync(set, &set.frames[0], 2);
    require(editor.slot == 0 && editor.delay == 255);
    require(editor.copyFrom == -1);
    require(editor.components == std::array{-3,4,7});
    require(std::string(editor.groups.data()) == "8");
    editor.sync({}, nullptr, 3);
    require(editor.frameId == -1 && editor.delay == 1 && editor.slot == 0);

    // Check the entire native range and avoid both provisional and global collisions.
    require(FrameEditor::freeId(set, [](auto id){return id < 500;}) == 501);
    require(FrameEditor::freeId(set, [](auto id){return id < 65535;}) == 65535);
    require(FrameEditor::freeId(set, [](auto){return true;}) == -1);

    require(FrameEditor::parseGroups("")->empty());
    require(FrameEditor::parseGroups(" 255\t0  99 ") == std::vector<std::uint8_t>{255,0,99});
    for (auto bad : {"1 -1", "1 +", "3e2", "1 256", "0x00", "1,2", "3 4294967296"})
        require(!FrameEditor::parseGroups(bad));
    set.skeleton.slots.front().groups.assign(255,255);
    editor.sync(set, &set.frames[0], 4);
    require(FrameEditor::parseGroups(editor.groups.data()) == set.skeleton.slots.front().groups);
    require(!FrameEditor::parseGroups(std::string(editor.groups.data()) + " 1"));
}

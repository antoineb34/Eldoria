#include "model/ModelOperations.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <string_view>

#include "session/Validation.h"

namespace eld::forge {
namespace {

using namespace graphics::model;

[[noreturn]] void invalid(const std::string& message) {
    throw ForgeError(ErrorKind::Operation, message);
}

template<class T>
auto named(std::vector<T>& values, const NamedGeometry& reference) {
    if (const auto* id = std::get_if<Id>(&reference)) {
        const auto result = std::ranges::find(values, *id, &T::id);
        if (result != values.end()) {
            return result;
        }
    } else {
        const auto& name = std::get<std::string>(reference);
        const auto result = std::ranges::find(values, name, &T::name);
        if (result != values.end()) {
            if (std::find_if(result + 1, values.end(), [&](const auto& value) { return value.name == name; }) != values.end()) {
                invalid("Ambiguous animation target: " + name);
            }
            return result;
        }
    }
    invalid("Animation target was not found");
}

template<class T>
void requireNewName(const std::vector<T>& values, const std::string& name) {
    if (name.empty() || std::ranges::find(values, name, &T::name) != values.end()) {
        invalid("Animation target name is empty or already in use: " + name);
    }
}


math::Mat4 inverse(const math::Mat4& matrix) {
    const auto result = math::inverseAffine(matrix);
    if (!result) {
        invalid("Joint bind transform must be finite and invertible");
    }
    return *result;
}

void editHierarchy(graphics::ModelDocument& document, const auto& edit) {
    const auto before = worldTransforms(document);
    edit();
    const auto after = worldTransforms(document);
    for (auto& skeleton : document.skeletons) {
        for (auto& joint : skeleton.joints) {
            const auto& a = before.at(joint.node);
            const auto& b = after.at(joint.node);
            bool changed = false;
            for (int row = 0; row < 4; ++row) {
                changed |= !std::equal(a.m[row], a.m[row] + 4, b.m[row]);
            }
            if (changed) {
                // Keep the original bind-space mapping as the hierarchy changes.
                joint.inverseBind = joint.inverseBind * a * inverse(b);
            }
        }
    }
}

void edit(ModelDraft& draft, const CreateSkeleton& command) {
    auto& document = draft.document;
    requireNewName(document.skeletons, command.name);
    document.skeletons.push_back({document.allocateId(), command.name, {}});
}

void edit(ModelDraft& draft, const AddJoint& command) {
    auto& document = draft.document;
    if (command.bind.affine) {
        invalid("Joint authoring requires a TRS bind transform");
    }
    auto& skeleton = *named(document.skeletons, command.skeleton);
    requireNewName(skeleton.joints, command.name);
    requireNewName(document.nodes, command.name);
    const auto parent = command.parent
        ? std::optional{named(skeleton.joints, *command.parent)->node} : std::nullopt;
    const auto nodeId = document.allocateId();
    document.nodes.push_back({.id = nodeId, .name = command.name, .parent = parent, .transform = command.bind});
    const auto world = worldTransforms(document);
    auto meshBind = math::Mat4::identity();
    const auto skin = std::ranges::find(document.skins, skeleton.id, &Skin::skeleton);
    if (skin != document.skins.end()) {
        const auto mesh = std::ranges::find_if(document.nodes, [&](const Node& node) { return node.skin == skin->id; });
        if (mesh != document.nodes.end()) {
            meshBind = world.at(mesh->id);
        }
    }
    skeleton.joints.push_back({document.allocateId(), nodeId, command.name, meshBind * inverse(world.at(nodeId))});
}

void edit(ModelDraft& draft, const RemoveJoint& command) {
    auto& document = draft.document;
    auto& skeleton = *named(document.skeletons, command.skeleton);
    const auto joint = named(skeleton.joints, command.joint);
    const auto node = std::ranges::find(document.nodes, joint->node, &Node::id);
    if (node->mesh || std::ranges::any_of(document.nodes, [&](const Node& child) { return child.parent == node->id; })) {
        invalid("Remove the joint's children or mesh binding first");
    }
    for (const auto& clip : document.animations) {
        if (std::ranges::any_of(clip.tracks, [&](const Track& track) { return track.node == node->id; })) {
            invalid("Remove the joint's animation tracks first");
        }
    }
    for (const auto& skin : document.skins) {
        if (skin.skeleton == skeleton.id && std::ranges::any_of(skin.weights, [&](const VertexWeight& weight) {
                return weight.joint == joint->id;
            })) {
            invalid("Remove the joint's vertex weights first");
        }
    }
    for (const auto& other : document.skeletons) {
        if (other.id != skeleton.id && std::ranges::find(other.joints, node->id, &Joint::node) != other.joints.end()) {
            invalid("Joint node is used by another skeleton");
        }
    }
    if (skeleton.joints.size() == 1 && std::ranges::find(document.skins, skeleton.id, &Skin::skeleton) != document.skins.end()) {
        invalid("A bound skeleton must retain at least one joint");
    }
    skeleton.joints.erase(joint);
    document.nodes.erase(node);
}

void edit(ModelDraft& draft, const ReparentJoint& command) {
    auto& document = draft.document;
    auto& skeleton = *named(document.skeletons, command.skeleton);
    const auto id = named(skeleton.joints, command.joint)->node;
    const auto parent = command.parent
        ? std::optional{named(skeleton.joints, *command.parent)->node} : std::nullopt;
    editHierarchy(document, [&] { named(document.nodes, NamedGeometry{id})->parent = parent; });
}

void edit(ModelDraft& draft, const SetBindTransform& command) {
    auto& document = draft.document;
    if (command.bind.affine) {
        invalid("Joint authoring requires a TRS bind transform");
    }
    auto& skeleton = *named(document.skeletons, command.skeleton);
    const auto id = named(skeleton.joints, command.joint)->node;
    editHierarchy(document, [&] { named(document.nodes, NamedGeometry{id})->transform = command.bind; });
}

void edit(ModelDraft& draft, const BindSkin& command) {
    auto& document = draft.document;
    auto& node = *named(document.nodes, command.node);
    auto& skeleton = *named(document.skeletons, command.skeleton);
    if (!node.mesh || node.skin || skeleton.joints.empty()) {
        invalid("Skin binding requires an unbound mesh node and a skeleton with joints");
    }
    const auto world = worldTransforms(document);
    const auto& meshWorld = world.at(node.id);
    const bool bound = std::ranges::find(document.skins, skeleton.id, &Skin::skeleton) != document.skins.end();
    for (auto& joint : skeleton.joints) {
        if (!bound) {
            joint.inverseBind = meshWorld * inverse(world.at(joint.node));
        } else {
            const auto previous = joint.inverseBind * world.at(joint.node);
            for (int row = 0; row < 4; ++row) {
                for (int col = 0; col < 4; ++col) {
                    if (!std::isfinite(previous.m[row][col]) ||
                        std::abs(previous.m[row][col] - meshWorld.m[row][col]) > 0.00001) {
                        invalid("This skeleton already has inverse binds for a different mesh space");
                    }
                }
            }
        }
    }
    node.skin = document.allocateId();
    document.skins.push_back({*node.skin, *node.mesh, skeleton.id, {}});
}

void edit(ModelDraft& draft, const AssignWeights& command) {
    auto& document = draft.document;
    const auto& node = *named(document.nodes, command.node);
    if (!node.skin || command.weights.size() > 4) {
        invalid("Weight assignment requires a skinned node and at most four influences");
    }
    auto* skin = &*std::ranges::find(document.skins, *node.skin, &Skin::id);
    auto* skeleton = &*std::ranges::find(document.skeletons, skin->skeleton, &Skeleton::id);
    const auto& mesh = *std::ranges::find(document.meshes, *node.mesh, &Mesh::id);
    std::set<Id> vertices;
    if (const auto* id = std::get_if<Id>(&command.vertexOrSelection)) {
        if (std::ranges::find(mesh.vertices, *id, &Vertex::id) == mesh.vertices.end()) {
            invalid("Vertex is outside the skinned mesh");
        }
        vertices.insert(*id);
    } else {
        const auto& selection = selectionFor(draft, std::get<std::string>(command.vertexOrSelection));
        if (selection.mesh != mesh.id) {
            invalid("Vertex selection is outside the skinned mesh");
        }
        const auto selected = selectedVertices(mesh, selection);
        vertices.insert(selected.begin(), selected.end());
        if (vertices.empty()) {
            invalid("Weight assignment requires a nonempty vertex selection");
        }
    }
    std::vector<std::pair<Id, double>> weights;
    double total = 0;
    std::set<Id> joints;
    for (const auto& item : command.weights) {
        const auto joint = named(skeleton->joints, item.joint)->id;
        if (!std::isfinite(item.weight) || item.weight <= 0 || item.weight > 1 || !joints.insert(joint).second) {
            invalid("Skin weights must be positive, finite and name distinct joints");
        }
        total += item.weight;
        weights.push_back({joint, item.weight});
    }
    if (!weights.empty() && std::abs(total - 1) > 0.0001) {
        invalid("Assigned skin weights must sum to one");
    }
    std::erase_if(skin->weights, [&](const VertexWeight& weight) { return vertices.contains(weight.vertex); });
    for (const auto vertex : vertices) {
        for (const auto& [joint, weight] : weights) {
            skin->weights.push_back({vertex, joint, weight});
        }
    }
}

void edit(ModelDraft& draft, const CreateClip& command) {
    auto& document = draft.document;
    requireNewName(document.animations, command.name);
    document.animations.push_back({.id = document.allocateId(), .name = command.name});
}

void edit(ModelDraft& draft, const DuplicateClip& command) {
    auto& document = draft.document;
    requireNewName(document.animations, command.name);
    auto clip = *named(document.animations, command.clip);
    clip.id = document.allocateId();
    clip.name = command.name;
    document.animations.push_back(std::move(clip));
}

void edit(ModelDraft& draft, const SetClipDuration& command) {
    named(draft.document.animations, command.clip)->duration = command.seconds;
}

auto trackAt(AnimationClip& clip, Id node, TrackProperty property) {
    return std::ranges::find_if(clip.tracks, [&](const Track& candidate) {
        return candidate.node == node && candidate.property == property;
    });
}

Track& trackFor(ModelDraft& draft, const TrackTarget& target) {
    auto& clip = *named(draft.document.animations, target.clip);
    const auto node = named(draft.document.nodes, target.node)->id;
    const auto track = trackAt(clip, node, target.property);
    if (track == clip.tracks.end()) {
        invalid("Animation track was not found");
    }
    return *track;
}

void interpolation(Interpolation value) {
    if (value < Interpolation::Step || value > Interpolation::Cubic) {
        invalid("Unsupported track interpolation");
    }
}

void edit(ModelDraft& draft, const AddTrack& command) {
    auto& clip = *named(draft.document.animations, command.target.clip);
    const auto& node = *named(draft.document.nodes, command.target.node);
    const auto property = command.target.property;
    interpolation(command.interpolation);
    if (property < TrackProperty::Translation || property > TrackProperty::Scale ||
        node.transform.affine || trackAt(clip, node.id, property) != clip.tracks.end()) {
        invalid("Animation track is duplicated or targets a property that cannot be edited");
    }
    clip.tracks.push_back({node.id, property, command.interpolation, {}});
}

void edit(ModelDraft& draft, const RemoveTrack& command) {
    auto& clip = *named(draft.document.animations, command.target.clip);
    const auto node = named(draft.document.nodes, command.target.node)->id;
    const auto track = trackAt(clip, node, command.target.property);
    if (track == clip.tracks.end()) {
        invalid("Animation track was not found");
    }
    clip.tracks.erase(track);
}

void edit(ModelDraft& draft, const SetInterpolation& command) {
    interpolation(command.interpolation);
    trackFor(draft, command.target).interpolation = command.interpolation;
}

auto keyAt(Track& track, double seconds) {
    const auto key = std::ranges::find(track.keys, seconds, &Keyframe::time);
    if (key == track.keys.end()) {
        invalid("Animation keyframe was not found");
    }
    return key;
}

void validateKey(const Track& track, const Keyframe& key) {
    const auto finite = [](math::Vec4 value) {
        return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) && std::isfinite(value.w);
    };
    const auto [x, y, z, w] = key.value;
    if (!finite(key.value) || !finite(key.inTangent) || !finite(key.outTangent) ||
        (track.property == TrackProperty::Rotation && std::abs(x*x + y*y + z*z + w*w - 1) > 0.0001f)) {
        invalid("Keyframe requires finite values and a unit quaternion for rotation");
    }
}

void addKey(Track& track, Keyframe key) {
    if (!std::isfinite(key.time) || key.time < 0) {
        invalid("Keyframe time must be finite and nonnegative");
    }
    validateKey(track, key);
    const auto after = std::ranges::lower_bound(track.keys, key.time, {}, &Keyframe::time);
    if (after != track.keys.end() && after->time == key.time) {
        invalid("A keyframe already exists at this time");
    }
    track.keys.insert(after, key);
}

void edit(ModelDraft& draft, const AddKeyframe& command) {
    addKey(trackFor(draft, command.target), command.key);
}

void edit(ModelDraft& draft, const RemoveKeyframe& command) {
    auto& track = trackFor(draft, command.target);
    track.keys.erase(keyAt(track, command.seconds));
}

void edit(ModelDraft& draft, const MoveKeyframe& command) {
    auto& track = trackFor(draft, command.target);
    const auto old = keyAt(track, command.fromSeconds);
    auto key = *old;
    key.time = command.toSeconds;
    track.keys.erase(old);
    addKey(track, key);
}

void edit(ModelDraft& draft, const SetKeyframeValue& command) {
    auto& track = trackFor(draft, command.target);
    validateKey(track, command.key);
    *keyAt(track, command.key.time) = command.key;
}

}

void apply(ModelDraft& draft, const AnimationCommand& command) {
    std::visit([&](const auto& operation) { edit(draft, operation); }, command);
}

}

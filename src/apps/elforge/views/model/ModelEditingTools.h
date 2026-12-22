#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "model/ModelCommand.h"

namespace eld::forge {
class ModelSession;
}

namespace eld::elforge {

// Each model tab remembers its tool inputs. Draft geometry and selections
// remain owned by Forge and the active document respectively.
class ModelEditingTools {
public:
    using Id = forge::GeometryId;
    using Operation = std::optional<forge::ModelCommand>;
    using Transform = std::optional<forge::GeometryTransform>;

    Operation primitive(const graphics::ModelDocument& document);
    void meshTools(const graphics::ModelDocument& document, const graphics::model::Mesh& mesh, Operation& operation);
    void select(const graphics::ModelDocument& document, const graphics::model::Mesh& mesh,
                forge::ElementKind kind, std::vector<Id>& elements);
    void transformTools(const graphics::ModelDocument& document, const graphics::model::Mesh& mesh,
                        Transform& transform, Operation& operation, const std::string& selection);
    void vertexTools(const graphics::model::Mesh& mesh, const std::vector<Id>& elements,
                     Operation& operation, const std::string& selection);
    void edgeTools(const graphics::model::Mesh& mesh, const std::vector<Id>& elements,
                   Operation& operation, const std::string& selection);

    // Returns the options actually checked by the native compiler.
    nlohmann::json nativeOptions(const forge::ModelSession& session, std::uint64_t previewRevision);
    nlohmann::json options() const;
    bool nativeReady() const { return nativeError_.empty(); }
    void clearTransform();

    std::optional<Id> textureMesh;
    int textureId = -1;
    bool keepTextureAttributes = false;
    char textureSearch[96] = {};
    float color[3] = {.7f,.7f,.7f};
    float extrusion[3] = {0,8,0};
    float inset = .2f, split = .5f, bevelDepth = 1.f;
    int uvAxis = 1;
    bool fitU = false;
    float uvUnits = 16.f, uvAngle = 0.f;
    float uvOffset[2] = {}, uvScale[2] = {1,1};
    float uvPadding = .05f;
    char materialName[96] = "New material";
    float materialColor[3] = {.7f,.7f,.7f}, opacity = 1.f;

private:
    Operation organic(const graphics::ModelDocument& document);
    int naturalShape_ = 0, seed_ = 1, sides_ = 7, count_ = 4, sink_ = 0;
    float variation_ = .55f, base_[3] = {};
    float sizes_[3][3] = {{126,198,113},{98,56,85},{92,62,92}};
    float colors_[4][3] = {{.52f,.37f,.22f},{.48f,.46f,.43f},{.35f,.49f,.20f},{.53f,.34f,.21f}};
    float leaves_[3] = {.37f,.53f,.24f};
    std::vector<forge::SweepSection> sections_ = {{{},12,10},{{6,48,3},9,7},{{25,91,6},5,5}};
    char organicName_[96] = {};
    std::string nativeWarning_;
    int shape_ = 0, segments_ = 12, rings_ = 8;
    float size_[3] = {16,16,16};
    char name_[96] = {};
    std::optional<Id> secondMesh_;
    int maxFaces_ = 128, booleanKind_ = 0;
    bool keepInputs_ = true;
    float minimum_[3] = {}, maximum_[3] = {};
    float translation_[3] = {}, rotation_[3] = {}, scale_[3] = {1,1,1};
    float pivot_[3] = {}, plane_ = 0, amount_ = .01f;
    int axis_ = 1, deformation_ = 0;
    float weldDistance_ = 0;
    bool keepSecond_ = false;
    bool quantizeColour_ = false, quantizeAlpha_ = false, quantizePositions_ = false;
    bool dropAttributes_ = false, normalizeSampler_ = false, approximateUv_ = false;
    double uvTolerance_ = .001;
    std::optional<std::uint64_t> checkedRevision_;
    std::string checkedOptions_, nativeError_, nativeSummary_;
};

}

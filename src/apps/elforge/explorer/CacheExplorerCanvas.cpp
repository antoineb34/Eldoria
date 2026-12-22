#include "explorer/CacheExplorer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>

#include <imgui.h>
#include <nlohmann/json.hpp>

#include "live/LiveWorkspace.h"

namespace eld::elforge {
using namespace eld::forge;

nlohmann::json ImageCanvas::options() const {
    auto result=nlohmann::json::object();
    if (quantize) result["quantize"]=true;
    if (discardHidden) result["discard_transparent_rgb"]=true;
    if (thresholdAlpha) result["alpha_threshold"]=threshold;
    if (growCanvas) result["resize_canvas"]=true;
    if (rebuildPalette) result["preserve_palette"]=false;
    return result;
}

graphics::Rgba ImageCanvas::colour() const {
    const auto channel=[](float value){
        return static_cast<std::uint8_t>(std::lround(std::clamp(value,0.f,1.f)*255));
    };
    return {channel(fill[0]),channel(fill[1]),channel(fill[2]),channel(fill[3])};
}

void ImageCanvas::pick(graphics::Rgba pixel) {
    fill={pixel.red/255.f,pixel.green/255.f,pixel.blue/255.f,pixel.alpha/255.f};
}

ImageOperation PixelGesture::operation(std::vector<Point> path) const {
    if (tool==ImageCanvas::Eraser) return EraseStroke{mask,std::move(path),radius};
    return PencilStroke{mask,std::move(path),colour,radius};
}

void PixelGesture::append(Point point) {
    if (!points.empty() && points.back()==point) return;
    if (points.size()>=MaxStrokePoints) throw std::runtime_error("Stroke cancelled. Use a shorter path.");
    // Only rasterize the newest segment during the drag. Release submits the
    // complete polyline as a single command, using the very same rasterizer.
    std::vector<Point> segment;
    if (!points.empty()) segment.push_back(points.back());
    segment.push_back(point);
    applyImageOperation(*pixels,selections,operation(std::move(segment)));
    points.push_back(point);
}

void CacheExplorer::prepareImageCanvas(AuxiliaryDocument& doc, const ImageSession& image) {
    auto& canvas=doc.canvas;
    const auto mask=image.selections().find(canvas.mask);
    if (mask==image.selections().end()) canvas.mask="all";
    const bool refresh=auxiliaryPreviewKey_!=doc.selection.key || auxiliaryPreviewRevision_!=doc.previewRevision ||
        auxiliaryPreviewMode_!=doc.previewMode || !canvasPixels_;
    if (refresh || canvasMask_!=canvas.mask || canvasShowsMask_!=canvas.showMask) {
        canvasMasks_.clear();
        canvasMask_=canvas.mask;
        canvasShowsMask_=canvas.showMask;
        auto pixels=std::make_shared<graphics::RgbaImage>(image.draft());
        if (mask!=image.selections().end()) {
            canvasMasks_.emplace(*mask);
            // Outside-mask shading only affects the viewport. The stroke
            // operation skips those pixels, and sampling uses image.draft().
            if (canvas.showMask) for (std::size_t i=0;i<pixels->pixels.size();++i) {
                if (mask->second.mask.pixels.at(i)) continue;
                auto& p=pixels->pixels[i];
                p={static_cast<std::uint8_t>((p.red+24)/2),static_cast<std::uint8_t>((p.green+39)/2),
                   static_cast<std::uint8_t>((p.blue+94)/2),static_cast<std::uint8_t>((p.alpha+192)/2)};
            }
        }
        canvasPixels_=std::move(pixels);
        if (refresh) {
            canvas.dimensions={static_cast<int>(image.draft().width),static_cast<int>(image.draft().height)};
            canvas.frameChoice=image.activeFrame();
        }
    }
    viewportPanel_.explorerCanvasAction=[this,&doc](ImVec2 origin,ImVec2 extent) {
        try { renderImageCanvas(doc,origin,extent); }
        catch (const std::exception& error) { pixelGesture_.reset(); doc.status=error.what(); }
    };
}

void CacheExplorer::renderImageCanvas(AuxiliaryDocument& doc, ImVec2 origin, ImVec2 extent) {
    if (doc.selection.key!=state_.selection.key || !canvasPixels_ || extent.x<=0 || extent.y<=0) return;
    auto& controls=doc.canvas;
    const auto width=canvasPixels_->width, height=canvasPixels_->height;
    if (!width || !height) return;
    const float areaWidth=static_cast<float>(state_.viewportWidth);
    const float areaHeight=static_cast<float>(state_.viewportHeight);
    const auto& io=ImGui::GetIO();
    const int frame=ImGui::GetFrameCount();
    const ImVec2 cursor=io.MousePos;
    const bool hovering=ImGui::IsWindowHovered() && cursor.x>=origin.x && cursor.y>=origin.y &&
        cursor.x<origin.x+extent.x && cursor.y<origin.y+extent.y;
    const float x=(cursor.x-origin.x)*areaWidth/extent.x;
    const float y=(cursor.y-origin.y)*areaHeight/extent.y;
    const auto permission=documentSaveStates_.find(doc.name);
    const bool editable=doc.fresh && !doc.delivered && !followingAgent() &&
        (doc.name.empty() || (permission!=documentSaveStates_.end() && permission->second.owned));
    if (pixelGesture_ && (!editable || pixelGesture_->key!=doc.selection.key ||
            pixelGesture_->draft!=doc.name || pixelGesture_->revision!=doc.revision ||
            pixelGesture_->previewRevision!=doc.previewRevision || pixelGesture_->lastFrame+1!=frame ||
            ImGui::IsKeyPressed(ImGuiKey_Escape))) {
        pixelGesture_.reset();
        doc.status="Stroke cancelled";
    }

    float fit=ImageCanvasView::fit(state_.viewportWidth,state_.viewportHeight,width,height);
    if (state_.activeTexture) {
        const auto& options=viewportPanel_.textureOptions();
        if (controls.textureZoom!=static_cast<int>(options.zoomMode)) {
            controls.textureZoom=static_cast<int>(options.zoomMode);
            controls.zoom=options.zoomMode==TextureZoomMode::Fit ? 0 : options.fixedScale();
            controls.panX=controls.panY=0;
        }
    }
    float scale=controls.zoom>0 ? controls.zoom : fit;
    if (hovering && !pixelGesture_) {
        if (io.MouseWheel!=0) {
            const float next=std::clamp(scale*std::pow(1.25f,io.MouseWheel),std::min(1.f,fit),std::max(256.f,fit));
            controls.panX+=(x-areaWidth*.5f-controls.panX)*(1-next/scale);
            controls.panY+=(y-areaHeight*.5f-controls.panY)*(1-next/scale);
            scale=controls.zoom=next;
        }
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
            controls.panX+=io.MouseDelta.x;
            controls.panY+=io.MouseDelta.y;
        }
    }
    auto& view=state_.imageCanvas.emplace();
    view.place(areaWidth,areaHeight,width,height,scale,controls.panX,controls.panY);
    view.grid=controls.grid;
    view.preview=canvasPixels_;
    const auto pick=hovering ? view.pixel(x,y,width,height) : std::nullopt;
    const auto screen=[&](float u,float v) {
        return ImVec2{origin.x+(view.left+u*scale)*extent.x/areaWidth,
                      origin.y+(view.top+v*scale)*extent.y/areaHeight};
    };
    auto* draw=ImGui::GetWindowDrawList();
    if (pick) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const float radius=controls.tool==ImageCanvas::Pencil || controls.tool==ImageCanvas::Eraser ? controls.radius : 0;
        const float u=pick->first, v=pick->second;
        const auto a=screen(u-radius,v-radius), b=screen(u+1+radius,v+1+radius);
        draw->AddRect(a,b,IM_COL32(12,15,18,205),0.f,3.f);
        draw->AddRect(a,b,IM_COL32(255,255,255,240));
        if (radius>0) draw->AddCircle(screen(u+.5f,v+.5f),(radius+.5f)*scale,IM_COL32(255,255,255,180));
        char label[80];
        std::snprintf(label,sizeof(label),"%u, %u   /   %.1fx",pick->first,pick->second,double(scale));
        const auto size=ImGui::CalcTextSize(label);
        const ImVec2 pos{origin.x+9,origin.y+extent.y-size.y-10};
        draw->AddRectFilled({pos.x-5,pos.y-3},{pos.x+size.x+5,pos.y+size.y+3},IM_COL32(18,22,29,225),3);
        draw->AddText(pos,IM_COL32_WHITE,label);
    }

    const auto submit=[&](ImageCommand command) {
        if (!authoringHost_->tryAccess([&](auto& workspace){
            applyAuxiliaryCommands(workspace,doc,{std::move(command)});
        })) doc.status="Forge busy. Retry the gesture.";
    };
    const bool clicked=pick && !pixelGesture_ && !ImGui::IsAnyItemActive() && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    if (pick && !pixelGesture_ && ((clicked && controls.tool==ImageCanvas::Pick) ||
            ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
        // Use the unfiltered draft. Checkerboard, channel views and masks
        // are presentation only.
        if (!authoringHost_->tryAccess([&](auto& workspace) {
            if (doc.name.empty()) {
                controls.pick(imageSourceSession_->sample({pick->first,pick->second}));
            } else if (const auto current=workspace.documentRevision(doc.name);
                    current && current->revision==doc.revision && current->previewRevision==doc.previewRevision)
                controls.pick(workspace.imageInspection(doc.name).sample({pick->first,pick->second}));
        })) doc.status="Forge busy. Sample again.";
        return;
    }
    if (clicked && editable) {
        const Point point{pick->first,pick->second};
        const auto tolerance=static_cast<std::uint8_t>(controls.tolerance);
        if (controls.tool==ImageCanvas::Wand) {
            controls.mask="canvas";
            submit(ImageCommand{Selection{"canvas",ConnectedRegion{point,tolerance}}});
            return;
        }
        if (const auto mask=canvasMasks_.find(controls.mask); controls.tool!=ImageCanvas::Box &&
            mask!=canvasMasks_.end() && !mask->second.mask.pixels.at(point.y*width+point.x)) {
            doc.status="Outside active mask";
            return;
        }
        if (controls.tool==ImageCanvas::Bucket) {
            submit(ImageCommand{ImageOperation{ConnectedFill{controls.mask,point,controls.colour(),tolerance}}});
            return;
        }
        auto& gesture=pixelGesture_.emplace();
        gesture.key=doc.selection.key;
        gesture.draft=doc.name;
        gesture.revision=doc.revision;
        gesture.previewRevision=doc.previewRevision;
        gesture.tool=controls.tool;
        gesture.radius=static_cast<std::uint8_t>(controls.radius);
        gesture.colour=controls.colour();
        gesture.mask=controls.mask;
        if (gesture.tool==ImageCanvas::Box) gesture.points={point,point};
        else {
            gesture.pixels=std::make_shared<graphics::RgbaImage>(*canvasPixels_);
            gesture.selections=canvasMasks_;
        }
    }
    if (!pixelGesture_) return;
    auto& gesture=*pixelGesture_;
    gesture.lastFrame=frame;
    if (gesture.tool==ImageCanvas::Box) {
        if (pick) gesture.points.back()={pick->first,pick->second};
        const auto a=gesture.points.front(), b=gesture.points.back();
        const Rectangle box{{std::min(a.x,b.x),std::min(a.y,b.y)},
            std::max(a.x,b.x)-std::min(a.x,b.x)+1,std::max(a.y,b.y)-std::min(a.y,b.y)+1};
        const auto begin=screen(box.origin.x,box.origin.y);
        const auto end=screen(box.origin.x+box.width,box.origin.y+box.height);
        draw->AddRectFilled(begin,end,IM_COL32(79,188,232,55));
        draw->AddRect(begin,end,IM_COL32(79,188,232,255),0.f,2.f);
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            controls.rectangle={int(box.origin.x),int(box.origin.y),int(box.width),int(box.height)};
            controls.mask="canvas";
            pixelGesture_.reset();
            submit(ImageCommand{Selection{"canvas",box}});
        }
    } else {
        if (pick) gesture.append({pick->first,pick->second});
        view.preview=gesture.pixels;
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            auto command=gesture.operation(std::move(gesture.points));
            pixelGesture_.reset();
            submit(ImageCommand{std::move(command)});
        }
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) pixelGesture_.reset();
}

} // namespace eld::elforge

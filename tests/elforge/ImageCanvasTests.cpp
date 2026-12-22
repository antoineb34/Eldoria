#include "explorer/ImageCanvasView.h"

#include <limits>
#include <stdexcept>

using namespace eld::elforge;

static void require(bool condition) {
    if (!condition) throw std::runtime_error("Image canvas transform regression");
}

int main() {
    ImageCanvasView view;
    float panX=200.f, panY=-200.f;
    const auto fit=view.fit(641,400,64,64);
    require(fit==6);
    view.place(641,400,64,64,fit,panX,panY);
    require(panX==0 && panY==0);
    require(view.left==128.5f && view.top==8);
    require(!view.pixel(128.49f,8,64,64));
    require(view.pixel(128.5f,8,64,64)==std::pair{0u,0u});
    require(view.pixel(134.5f,14,64,64)==std::pair{1u,1u});
    require(view.pixel(512.49f,391.99f,64,64)==std::pair{63u,63u});
    require(!view.pixel(512.5f,8,64,64));
    require(!view.pixel(128.5f,392,64,64));
    require(!view.pixel(std::numeric_limits<float>::quiet_NaN(),30,64,64));

    // Zoom beyond the available area and pan to opposite corners.
    panX=9999;
    panY=-9999;
    view.place(320,240,64,64,16,panX,panY);
    require(view.left==0 && view.top==-784);
    require(view.pixel(0,0,64,64)==std::pair{0u,49u});
    require(view.pixel(319.9f,239.9f,64,64)==std::pair{19u,63u});
    panX=-9999;
    panY=9999;
    view.place(320,240,64,64,16,panX,panY);
    require(view.pixel(0,0,64,64)==std::pair{44u,0u});
    require(view.pixel(319.9f,239.9f,64,64)==std::pair{63u,14u});

    // A tall sprite fits below 1:1. Padding must never hit an edge pixel.
    const auto reduced=view.fit(320,256,64,512);
    require(reduced==.5f);
    view.place(320,256,64,512,reduced,panX,panY);
    require(!view.pixel(143.9f,0,64,512));
    require(view.pixel(144,0,64,512)==std::pair{0u,0u});
    require(view.pixel(175.75f,255.75f,64,512)==std::pair{63u,511u});
    require(!view.pixel(176,255.75f,64,512));
}

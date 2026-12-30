#include "RenderTarget.h"
#include "render/backend/Backend.h"

#include <stdexcept>
#include <utility>

namespace eld::render
{
    RenderTarget::RenderTarget(std::unique_ptr<TargetStorage> storage)
        : storage_(std::move(storage))
    {
    }

    RenderTarget::~RenderTarget() = default;
    RenderTarget::RenderTarget(RenderTarget&&) noexcept = default;
    RenderTarget& RenderTarget::operator=(RenderTarget&&) noexcept = default;

    TargetStorage& RenderTarget::storage() const
    {
        if (!storage_)
            throw std::logic_error("Moved-from render target");
        return *storage_;
    }

    Viewport RenderTarget::viewport() const { return storage().viewport(); }
    int RenderTarget::width() const { return static_cast<int>(viewport().width); }
    int RenderTarget::height() const { return static_cast<int>(viewport().height); }

    void RenderTarget::resize(int width, int height)
    {
        if (width <= 0 || height <= 0)
            throw std::invalid_argument("Render target dimensions must be positive");
        storage().resize(width, height);
    }

    RenderTarget Backend::makeTarget(std::unique_ptr<TargetStorage> storage)
    {
        return RenderTarget(std::move(storage));
    }

    TargetStorage& Backend::storage(const RenderTarget& target)
    {
        return target.storage();
    }
}

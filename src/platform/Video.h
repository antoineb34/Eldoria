#pragma once

namespace eld::platform
{
    // Keep SDL video initialized while creating and using native windows.
    class Video
    {
    public:
        Video();
        ~Video();

        Video(const Video&) = delete;
        Video& operator=(const Video&) = delete;
    };
}

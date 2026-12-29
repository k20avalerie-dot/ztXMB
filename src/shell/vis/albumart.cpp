#include "albumart.h"

bool albumPalette(const std::filesystem::path &track, AlbumPalette &out)
{
    (void)track;
    (void)out;
    return false;
}

bool albumImage(const std::filesystem::path &track, std::vector<unsigned char> &rgba, int &width, int &height)
{
    (void)track;
    (void)rgba;
    (void)width;
    (void)height;
    return false;
}

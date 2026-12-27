#pragma once

#include <algorithm>
#include <cmath>

namespace chordengine::ui
{
// The editor geometry (points). The 800x800 design (0.6.0; 800x650 before
// the NOTES row and chord boxes) scales between the two bounds with its
// aspect ratio.
inline constexpr int editorDesignWidth = 800;
inline constexpr int editorDesignHeight = 800;
inline constexpr int editorMinimumWidth = 640;
inline constexpr int editorMinimumHeight = 640;
inline constexpr int editorMaximumWidth = 1280;
inline constexpr int editorMaximumHeight = 1280;

// Where the opening size comes from (0.6.2). The plug-in saves no window size;
// a size the DAW saved arrives through the host and always wins. The design
// size is used wherever it fits. On a smaller screen the editor opens smaller:
// `availableWidth` x `availableHeight` is the screen without menu bar, Dock
// and taskbar, in points, and the reserve is what a DAW puts around the editor
// (title bar, plug-in header). 1366 x 768 with the Windows taskbar gives 640.
// Only when even editorMinimumWidth does not fit (a 1080p laptop at 150 %) does
// it go below that, never under editorSmallScreenWidth. 0 = screen unknown.
inline constexpr int editorSmallScreenWidth = 480;
inline constexpr int editorHostReserveWidth = 24;
inline constexpr int editorHostReserveHeight = 88;
inline int editorOpeningWidth(double availableWidth, double availableHeight)
{
    if (!(availableWidth > 0.0) || !(availableHeight > 0.0))
        return editorDesignWidth;
    const double room = std::min(availableWidth - editorHostReserveWidth,
                                 (availableHeight - editorHostReserveHeight) * editorDesignWidth / editorDesignHeight);
    return std::clamp(static_cast<int>(std::floor(room)), editorSmallScreenWidth, editorDesignWidth);
}
inline int editorSmallestWidthFor(int openingWidth) { return std::min(openingWidth, editorMinimumWidth); }

// The editor's size for a given width (keeps the design aspect).
void editorSizeForWidth(int width, int& outWidth, int& outHeight, int smallestWidth = editorMinimumWidth);
} // namespace chordengine::ui

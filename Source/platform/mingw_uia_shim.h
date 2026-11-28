#pragma once

// The MinGW SDK used by the sibling builds omits this UI Automation enum.
#if defined(_WIN32) && defined(__MINGW32__)
enum CaretPosition
{
    CaretPosition_Unknown = 0,
    CaretPosition_EndOfLine = 1,
    CaretPosition_BeginningOfLine = 2
};
#endif

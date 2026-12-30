#pragma once

#include <cstddef>
#include <cstdint>

// Value types and constants of the editor's immediate-mode UI (Gui.h). They belong to no UI package.
namespace Engine
{
struct GuiVec2
{
    float x = 0.f, y = 0.f;
    constexpr GuiVec2() = default;
    constexpr GuiVec2(float x_, float y_) : x(x_), y(y_) {}
};
struct GuiVec4
{
    float x = 0.f, y = 0.f, z = 0.f, w = 0.f;
    constexpr GuiVec4() = default;
    constexpr GuiVec4(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}
};

using GuiU32 = unsigned int;            // a colour: red in the low byte, alpha in the high one
using GuiID = unsigned int;
using GuiWchar = unsigned short;
using GuiTextureID = unsigned long long;  // IGraphicsTexture::GetUiHandle, IView::GetUiTextureHandle

#define GUI_COL32_A_SHIFT 24
#define GUI_COL32_A_MASK 0xFF000000u
#define GUI_COL32_WHITE 0xFFFFFFFFu
#define GUI_COL32(R, G, B, A) ((::Engine::GuiU32(A) << 24) | (::Engine::GuiU32(B) << 16) | \
    (::Engine::GuiU32(G) << 8) | ::Engine::GuiU32(R))
#define GUI_ARRAYSIZE(ARRAY) (static_cast<int>(sizeof(ARRAY) / sizeof(*(ARRAY))))

using GuiCol = int;
using GuiCond = int;
using GuiDataType = int;
using GuiMouseButton = int;
using GuiMouseCursor = int;
using GuiStyleVar = int;
using GuiDrawFlags = int;
using GuiButtonFlags = int;
using GuiChildFlags = int;
using GuiColorEditFlags = int;
using GuiComboFlags = int;
using GuiDragDropFlags = int;
using GuiFocusedFlags = int;
using GuiHoveredFlags = int;
using GuiInputTextFlags = int;
using GuiPopupFlags = int;
using GuiSelectableFlags = int;
using GuiSliderFlags = int;
using GuiTabBarFlags = int;
using GuiTabItemFlags = int;
using GuiTableColumnFlags = int;
using GuiTableFlags = int;
using GuiTreeNodeFlags = int;
using GuiWindowFlags = int;

enum GuiKey : int
{
    GuiKey_None = 0, GuiKey_NamedKey_BEGIN = 512, GuiKey_Tab = 512, GuiKey_LeftArrow, GuiKey_RightArrow,
    GuiKey_UpArrow, GuiKey_DownArrow, GuiKey_PageUp, GuiKey_PageDown, GuiKey_Home, GuiKey_End, GuiKey_Insert,
    GuiKey_Delete, GuiKey_Backspace, GuiKey_Space, GuiKey_Enter, GuiKey_Escape, GuiKey_LeftCtrl, GuiKey_LeftShift,
    GuiKey_LeftAlt, GuiKey_LeftSuper, GuiKey_RightCtrl, GuiKey_RightShift, GuiKey_RightAlt, GuiKey_RightSuper,
    GuiKey_Menu, GuiKey_0, GuiKey_1, GuiKey_2, GuiKey_3, GuiKey_4, GuiKey_5, GuiKey_6, GuiKey_7, GuiKey_8, GuiKey_9,
    GuiKey_A, GuiKey_B, GuiKey_C, GuiKey_D, GuiKey_E, GuiKey_F, GuiKey_G, GuiKey_H, GuiKey_I, GuiKey_J, GuiKey_K,
    GuiKey_L, GuiKey_M, GuiKey_N, GuiKey_O, GuiKey_P, GuiKey_Q, GuiKey_R, GuiKey_S, GuiKey_T, GuiKey_U, GuiKey_V,
    GuiKey_W, GuiKey_X, GuiKey_Y, GuiKey_Z, GuiKey_F1, GuiKey_F2, GuiKey_F3, GuiKey_F4, GuiKey_F5, GuiKey_F6,
    GuiKey_F7, GuiKey_F8, GuiKey_F9, GuiKey_F10, GuiKey_F11, GuiKey_F12, GuiKey_F13, GuiKey_F14, GuiKey_F15,
    GuiKey_F16, GuiKey_F17, GuiKey_F18, GuiKey_F19, GuiKey_F20, GuiKey_F21, GuiKey_F22, GuiKey_F23, GuiKey_F24,
    GuiKey_Apostrophe, GuiKey_Comma, GuiKey_Minus, GuiKey_Period, GuiKey_Slash, GuiKey_Semicolon, GuiKey_Equal,
    GuiKey_LeftBracket, GuiKey_Backslash, GuiKey_RightBracket, GuiKey_GraveAccent, GuiKey_CapsLock,
    GuiKey_ScrollLock, GuiKey_NumLock, GuiKey_PrintScreen, GuiKey_Pause, GuiKey_Keypad0, GuiKey_Keypad1,
    GuiKey_Keypad2, GuiKey_Keypad3, GuiKey_Keypad4, GuiKey_Keypad5, GuiKey_Keypad6, GuiKey_Keypad7, GuiKey_Keypad8,
    GuiKey_Keypad9, GuiKey_KeypadDecimal, GuiKey_KeypadDivide, GuiKey_KeypadMultiply, GuiKey_KeypadSubtract,
    GuiKey_KeypadAdd, GuiKey_KeypadEnter, GuiKey_KeypadEqual, GuiKey_AppBack, GuiKey_AppForward, GuiKey_Oem102,
    GuiKey_GamepadStart, GuiKey_GamepadBack, GuiKey_GamepadFaceLeft, GuiKey_GamepadFaceRight, GuiKey_GamepadFaceUp,
    GuiKey_GamepadFaceDown, GuiKey_GamepadDpadLeft, GuiKey_GamepadDpadRight, GuiKey_GamepadDpadUp,
    GuiKey_GamepadDpadDown, GuiKey_GamepadL1, GuiKey_GamepadR1, GuiKey_GamepadL2, GuiKey_GamepadR2,
    GuiKey_GamepadL3, GuiKey_GamepadR3, GuiKey_GamepadLStickLeft, GuiKey_GamepadLStickRight, GuiKey_GamepadLStickUp,
    GuiKey_GamepadLStickDown, GuiKey_GamepadRStickLeft, GuiKey_GamepadRStickRight, GuiKey_GamepadRStickUp,
    GuiKey_GamepadRStickDown, GuiKey_MouseLeft, GuiKey_MouseRight, GuiKey_MouseMiddle, GuiKey_MouseX1,
    GuiKey_MouseX2, GuiKey_MouseWheelX, GuiKey_MouseWheelY, GuiKey_ReservedForModCtrl, GuiKey_ReservedForModShift,
    GuiKey_ReservedForModAlt, GuiKey_ReservedForModSuper, GuiKey_NamedKey_END,
    GuiKey_NamedKey_COUNT = GuiKey_NamedKey_END - GuiKey_NamedKey_BEGIN,
};

enum GuiCol_
{
    GuiCol_Text, GuiCol_TextDisabled, GuiCol_WindowBg, GuiCol_ChildBg, GuiCol_PopupBg, GuiCol_Border,
    GuiCol_BorderShadow, GuiCol_FrameBg, GuiCol_FrameBgHovered, GuiCol_FrameBgActive, GuiCol_TitleBg,
    GuiCol_TitleBgActive, GuiCol_TitleBgCollapsed, GuiCol_MenuBarBg, GuiCol_ScrollbarBg, GuiCol_ScrollbarGrab,
    GuiCol_ScrollbarGrabHovered, GuiCol_ScrollbarGrabActive, GuiCol_CheckMark, GuiCol_CheckboxSelectedBg,
    GuiCol_SliderGrab, GuiCol_SliderGrabActive, GuiCol_Button, GuiCol_ButtonHovered, GuiCol_ButtonActive,
    GuiCol_Header, GuiCol_HeaderHovered, GuiCol_HeaderActive, GuiCol_Separator, GuiCol_SeparatorHovered,
    GuiCol_SeparatorActive, GuiCol_ResizeGrip, GuiCol_ResizeGripHovered, GuiCol_ResizeGripActive,
    GuiCol_InputTextCursor, GuiCol_TabHovered, GuiCol_Tab, GuiCol_TabSelected, GuiCol_TabSelectedOverline,
    GuiCol_TabDimmed, GuiCol_TabDimmedSelected, GuiCol_TabDimmedSelectedOverline, GuiCol_DockingPreview,
    GuiCol_DockingEmptyBg, GuiCol_PlotLines, GuiCol_PlotLinesHovered, GuiCol_PlotHistogram,
    GuiCol_PlotHistogramHovered, GuiCol_TableHeaderBg, GuiCol_TableBorderStrong, GuiCol_TableBorderLight,
    GuiCol_TableRowBg, GuiCol_TableRowBgAlt, GuiCol_TextLink, GuiCol_TextSelectedBg, GuiCol_TreeLines,
    GuiCol_DragDropTarget, GuiCol_DragDropTargetBg, GuiCol_UnsavedMarker, GuiCol_NavCursor,
    GuiCol_NavWindowingHighlight, GuiCol_NavWindowingDimBg, GuiCol_ModalWindowDimBg, GuiCol_COUNT,
};

enum GuiWindowFlags_
{
    GuiWindowFlags_NoMove = 4, GuiWindowFlags_AlwaysAutoResize = 0x40, GuiWindowFlags_NoScrollbar = 8,
    GuiWindowFlags_NoSavedSettings = 0x100, GuiWindowFlags_NoDocking = 0x80000,
    GuiWindowFlags_NoScrollWithMouse = 0x10, GuiWindowFlags_NoDecoration = 0x2b,
    GuiWindowFlags_HorizontalScrollbar = 0x800, GuiWindowFlags_NoTitleBar = 1, GuiWindowFlags_NoResize = 2,
    GuiWindowFlags_NoCollapse = 0x20, GuiWindowFlags_NoBackground = 0x80, GuiWindowFlags_MenuBar = 0x400,
    GuiWindowFlags_NoFocusOnAppearing = 0x1000, GuiWindowFlags_NoInputs = 0x30200, GuiWindowFlags_NoNav = 0x30000,
};
enum GuiChildFlags_
{
    GuiChildFlags_Borders = 1, GuiChildFlags_AutoResizeY = 0x20, GuiChildFlags_ResizeX = 4,
    GuiChildFlags_ResizeY = 8, GuiChildFlags_FrameStyle = 0x80, GuiChildFlags_AlwaysUseWindowPadding = 2,
};
enum GuiHoveredFlags_
{
    GuiHoveredFlags_None = 0, GuiHoveredFlags_ChildWindows = 1, GuiHoveredFlags_RootAndChildWindows = 3,
    GuiHoveredFlags_AllowWhenBlockedByPopup = 0x20, GuiHoveredFlags_AllowWhenBlockedByActiveItem = 0x80,
    GuiHoveredFlags_AllowWhenDisabled = 0x400, GuiHoveredFlags_DelayNormal = 0x10000,
    GuiHoveredFlags_DelayShort = 0x8000, GuiHoveredFlags_RectOnly = 0x3a0,
};
enum GuiFocusedFlags_
{
    GuiFocusedFlags_ChildWindows = 1, GuiFocusedFlags_RootWindow = 2, GuiFocusedFlags_RootAndChildWindows = 3,
};
enum GuiTreeNodeFlags_
{
    GuiTreeNodeFlags_Selected = 1, GuiTreeNodeFlags_Framed = 2, GuiTreeNodeFlags_AllowOverlap = 4,
    GuiTreeNodeFlags_DefaultOpen = 0x20, GuiTreeNodeFlags_OpenOnDoubleClick = 0x40,
    GuiTreeNodeFlags_OpenOnArrow = 0x80, GuiTreeNodeFlags_Leaf = 0x100, GuiTreeNodeFlags_SpanAvailWidth = 0x800,
    GuiTreeNodeFlags_NoTreePushOnOpen = 8, GuiTreeNodeFlags_FramePadding = 0x400,
};
enum GuiSelectableFlags_
{
    GuiSelectableFlags_NoAutoClosePopups = 1, GuiSelectableFlags_SpanAllColumns = 2,
    GuiSelectableFlags_AllowDoubleClick = 4, GuiSelectableFlags_Disabled = 8,
    GuiSelectableFlags_AllowOverlap = 0x10,
};
enum GuiSliderFlags_
{
    GuiSliderFlags_Logarithmic = 0x20, GuiSliderFlags_NoInput = 0x80, GuiSliderFlags_AlwaysClamp = 0x600,
};
enum GuiInputTextFlags_
{
    GuiInputTextFlags_EnterReturnsTrue = 0x40, GuiInputTextFlags_ReadOnly = 0x200,
    GuiInputTextFlags_AutoSelectAll = 0x1000, GuiInputTextFlags_CharsDecimal = 1,
};
enum GuiPopupFlags_
{
    GuiPopupFlags_AnyPopupId = 0x400, GuiPopupFlags_AnyPopupLevel = 0x800, GuiPopupFlags_AnyPopup = 0xc00,
    GuiPopupFlags_MouseButtonRight = 8, GuiPopupFlags_NoOpenOverItems = 0x100,
};
enum GuiColorEditFlags_
{
    GuiColorEditFlags_NoAlpha = 2, GuiColorEditFlags_NoPicker = 4, GuiColorEditFlags_NoInputs = 0x20,
    GuiColorEditFlags_NoTooltip = 0x40, GuiColorEditFlags_NoLabel = 0x80, GuiColorEditFlags_Float = 0x1000000,
    GuiColorEditFlags_NoDragDrop = 0x200,
};
enum GuiTableFlags_
{
    GuiTableFlags_Resizable = 1, GuiTableFlags_Sortable = 8, GuiTableFlags_RowBg = 0x40,
    GuiTableFlags_Borders = 0x780, GuiTableFlags_BordersInnerV = 0x200, GuiTableFlags_SizingFixedFit = 0x2000,
    GuiTableFlags_SizingStretchProp = 0x6000, GuiTableFlags_SizingStretchSame = 0x8000,
    GuiTableFlags_ScrollY = 0x2000000,
};
enum GuiTableColumnFlags_
{
    GuiTableColumnFlags_WidthStretch = 8, GuiTableColumnFlags_WidthFixed = 0x10,
};
enum GuiButtonFlags_
{
    GuiButtonFlags_MouseButtonLeft = 1, GuiButtonFlags_MouseButtonRight = 2, GuiButtonFlags_MouseButtonMiddle = 4,
};
enum GuiStyleVar_
{
    GuiStyleVar_Alpha = 0, GuiStyleVar_WindowPadding = 2, GuiStyleVar_WindowRounding = 3,
    GuiStyleVar_WindowBorderSize = 4, GuiStyleVar_ChildRounding = 7, GuiStyleVar_PopupRounding = 9,
    GuiStyleVar_FramePadding = 0xb, GuiStyleVar_FrameRounding = 0xc, GuiStyleVar_ItemSpacing = 0xe,
    GuiStyleVar_ItemInnerSpacing = 0xf, GuiStyleVar_IndentSpacing = 0x10,
    GuiStyleVar_FrameBorderSize = 0xd,
};
enum GuiMouseCursor_
{
    GuiMouseCursor_None = -1, GuiMouseCursor_Arrow = 0, GuiMouseCursor_TextInput = 1, GuiMouseCursor_ResizeAll = 2,
    GuiMouseCursor_ResizeNS = 3, GuiMouseCursor_ResizeEW = 4, GuiMouseCursor_ResizeNESW = 5,
    GuiMouseCursor_ResizeNWSE = 6, GuiMouseCursor_Hand = 7, GuiMouseCursor_NotAllowed = 0xa,
};
enum GuiMouseButton_
{
    GuiMouseButton_Left = 0, GuiMouseButton_Right = 1, GuiMouseButton_Middle = 2,
};
enum GuiComboFlags_
{
    GuiComboFlags_HeightLargest = 0x10,
};
enum GuiDragDropFlags_
{
    GuiDragDropFlags_SourceNoPreviewTooltip = 1, GuiDragDropFlags_SourceAllowNullID = 8,
    GuiDragDropFlags_AcceptBeforeDelivery = 0x400, GuiDragDropFlags_AcceptNoDrawDefaultRect = 0x800,
};
enum GuiDir
{
    GuiDir_Left = 0, GuiDir_Right = 1, GuiDir_Up = 2, GuiDir_Down = 3,
};
enum GuiCond_
{
    GuiCond_None = 0, GuiCond_Always = 1, GuiCond_Once = 2, GuiCond_FirstUseEver = 4, GuiCond_Appearing = 8,
};
enum GuiDataType_
{
    GuiDataType_S32 = 4, GuiDataType_U32 = 5, GuiDataType_Float = 8, GuiDataType_Double = 9,
};
enum GuiDrawFlags_
{
    GuiDrawFlags_None = 0, GuiDrawFlags_Closed = 0x200, GuiDrawFlags_RoundCornersTop = 0x30,
    GuiDrawFlags_RoundCornersBottom = 0xc0, GuiDrawFlags_RoundCornersLeft = 0x50,
    GuiDrawFlags_RoundCornersRight = 0xa0, GuiDrawFlags_RoundCornersAll = 0xf0,
};
}

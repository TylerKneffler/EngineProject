#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include "Core/Inspection/IInspectorUi.h"

namespace Engine::Editor
{
// Avoid Windows macro collisions with method names in this interface.
#ifdef Combo
#undef Combo
#endif
#ifdef Tooltip
#undef Tooltip
#endif

struct EditorUiVec2 { float x = 0.f, y = 0.f; };
using EditorUiColor = Engine::Core::InspectorColor;
struct EditorUiPercentageSegment
{
    const char* label = nullptr;
    float percentage = 0.f;
    EditorUiColor color{};
};
struct EditorUiViewportInput
{
    EditorUiVec2 available;
    EditorUiVec2 screenMin;
    EditorUiVec2 screenMax;
    EditorUiVec2 mouseDelta;
    EditorUiVec2 mousePosInViewport;
    float mouseWheel = 0.f;
    float flyWheel = 0.f;           // wheel steps of the constant-speed flight
    bool hovered = false;
    bool viewportDragActive = false;
    bool rawLeftClicked = false;
    bool leftClicked = false;
    bool leftDown = false;
    bool leftReleased = false;
    bool rightDown = false;
    bool leftHeld = false;  // the left button itself, also with Alt, which gives the editor's panels the right one
    bool middleDown = false;
    bool zoomDragDown = false;
    bool modelDepthDown = false;
    bool modelGroupSelectDown = false;
    float keyPanDX = 0.f;
    float keyPanDY = 0.f;
    float keyDolly = 0.f;
};

struct EditorUiUvMapResult
{
    bool coordinatesChanged = false;
    bool selectionChanged = false;
};

enum class EditorUiHierarchyDropPosition { None, Before, AsChild, After };

enum class EditorUiObjectIcon
{
    Object,
    Light,
    Camera,
    Audio,
    Mesh,
    Sprite,
    Physics,
    UserInterface,
    Transform
};

struct EditorUiHierarchyDropResult
{
    EditorUiHierarchyDropPosition position = EditorUiHierarchyDropPosition::None;
    const void* data = nullptr;
    size_t size = 0;
};

struct EditorUiObjectRowResult
{
    bool contextMenuRequested = false;
    bool open = false;
    bool clicked = false;
    bool doubleClicked = false;
    bool nameChanged = false;
    bool enabledChanged = false;
    bool overlaysChanged = false;
    const void* droppedItem = nullptr;
    EditorUiHierarchyDropPosition dropPosition = EditorUiHierarchyDropPosition::None;
    bool dragActive = false;
    bool dropHovered = false;
    int dropDepth = -1;
};

struct EditorUiContextMenuResult
{
    bool propertiesRequested = false;
    bool copyRequested = false;
    bool cutRequested = false;
    bool pasteRequested = false;
    bool addRequested = false;
    bool addSpriteRequested = false;
    bool addParticleEmitterRequested = false;
    bool addLightProbeRequested = false;
    bool addLightProbeGroupRequested = false;
    int createItem = -1;             // a registered Create entry (EditorExtensions::CreateItems), -1: none
    std::string primitive3D;
    bool unpackRequested = false;
    bool combineRequested = false;   // Combine Into Mesh (EditorState::CombineSelectionIntoMesh)
    bool deleteRequested = false;
};

struct EditorUiPrefabMenuResult
{
    bool propertiesRequested = false;
    bool copyRequested = false;
    bool cutRequested = false;
    bool pasteRequested = false;
    bool editRequested = false;
    bool applyRequested = false;
    bool applyAllRequested = false;
    bool revertRequested = false;
    bool unpackRequested = false;
    bool combineRequested = false;
    bool deleteRequested = false;
};

struct EditorUiDragDropPayloadResult
{
    const void* data = nullptr;
    size_t size = 0;
    bool delivered = false;
};

struct EditorUiAssetCreateMenuResult
{
    bool folderRequested = false;
    bool scriptRequested = false;
    bool pasteRequested = false;
};

struct EditorUiAssetItemMenuResult
{
    bool copyRequested = false;
    bool cutRequested = false;
    bool pasteRequested = false;
    bool renameRequested = false;
    bool deleteRequested = false;
    bool packMeshesRequested = false;
    bool extractMeshesRequested = false;
    bool extractModelAssetsRequested = false;
    bool createTrackAnimationRequested = false;
};

struct EditorUiTextEditResult
{
    bool submitted = false;
    bool deactivated = false;
};

struct EditorUiBreadcrumbResult
{
    bool clicked = false;
    int childSelected = -1;
};

struct EditorUiAssetTileResult
{
    bool clicked = false;
    bool doubleClicked = false;
};

// Package-neutral immediate UI facade used throughout Editor/Core/View.
class IEditorUi : public Engine::Core::IInspectorUi
{
public:
    virtual ~IEditorUi() = default;
    virtual void SetNextWindowRect(float x, float y, float width, float height) = 0;
    virtual bool BeginWindow(const char* title, bool* open, bool noPadding = false) = 0;
    // Edge-to-edge render surface with window scrolling disabled.
    virtual bool BeginViewportWindow(const char* title, bool* open)
    { return BeginWindow(title, open, true); }
    virtual bool CurrentWindowScreenRect(float&, float&, float&, float&) const
    { return false; }
    virtual bool BeginModal(const char*, bool) { return false; }
    virtual void EndModal() {}
    virtual void CloseModal() {}
    // Starts a transient panel over the current viewport without reserving layout space.
    virtual bool BeginViewportOverlay(const char* id, float width, float height) = 0;
    // Draws rotated tabs attached to the viewport's right edge.
    virtual int ViewportSideTabs(const char* id, const char* const* labels,
        int count, int active, float panelWidth) = 0;
    // Compact controls across the top of the viewport; EndViewportHeader ends it.
    virtual bool BeginViewportHeader(const char* id, float width) = 0;
    virtual bool EndViewportHeader() = 0;
    virtual bool BeginViewportHeaderDropdown(const char* id,
        const char* preview, float width, float maxHeight) = 0;
    virtual void EndViewportHeaderDropdown() = 0;
    virtual void EndWindow() = 0;
    virtual bool IsWindowFocused() const { return false; }
    virtual void WindowTitleTooltip(const char*) {}
    virtual EditorUiBreadcrumbResult Breadcrumb(const char* label,
        const char* const* childFolders, int childFolderCount) = 0;
    virtual void BeginTextWrap() = 0;
    virtual void EndTextWrap() = 0;
    virtual void Spacing() = 0;
    virtual bool SearchInput(const char* label, char* buffer, size_t size,
        const char*) { return InputText(label, buffer, size); }
    virtual void ReadOnlyTextBlock(const char* label, const char* text,
        bool scrollToBottom = false, float reservedBottom = 0.f) = 0;
    virtual bool ColorEdit4(const char* label, float* color) = 0;
    virtual bool ComponentHeader(EditorUiObjectIcon, const char* label,
        bool defaultOpen = true) { return CollapsingHeader(label, defaultOpen); }
    virtual void SetNextComponentHeaderOpen(bool) {}
    virtual void ScrollItemIntoView() {}
    virtual bool TreeNode(const void* id, const char* label, bool selected, bool leaf, bool defaultOpen = false) = 0;
    virtual void TreePop() = 0;
    virtual EditorUiObjectRowResult ObjectTreeRow(const void* id,
        EditorUiObjectIcon icon, char* name, size_t size,
        bool* enabled, bool selected, bool leaf, bool lockName,
        bool enabledInHierarchy, int hierarchyDepth, bool lastSibling,
        uint64_t ancestorGuideMask, bool expandForFilter = false,
        uint8_t* editorOverlays = nullptr, uint8_t extraOverlayOptions = 0) = 0;
    virtual void ObjectTreePop() = 0;
    // A tree row scrolled out of view: reserves its height without drawing
    // it and says whether it is open (its children follow, then
    // ObjectTreePop as for a drawn row). False: draw it (ObjectTreeRow).
    // The city's Play scene has hundreds of thousands of objects, and
    // drawing every row cost the Hierarchy ~64 ms a frame (2026-12-03).
    virtual bool SkipObjectTreeRowIfClipped(const void*, bool, bool, bool& open) { open = false; return false; }
    virtual EditorUiHierarchyDropResult HierarchyDropTarget(const char* type) = 0;
    virtual EditorUiHierarchyDropResult HierarchyBackgroundDropTarget(const char* type) = 0;
    virtual EditorUiObjectRowResult ObjectHeader(const void* id, char* name, size_t size,
        bool* enabled, bool lockName) = 0;
    virtual EditorUiAssetTileResult AssetTile(const char* label,
        const char* fallbackIcon, void* texture, bool selected, float size) = 0;
    virtual float AvailableContentWidth() const = 0;
    // Test a region at the current cursor before preparing expensive UI content.
    virtual bool IsRectVisible(float, float) const { return true; }
    virtual EditorUiContextMenuResult ContextMenu(const void* id,
        const char* addLabel, const char* deleteLabel,
        bool objectCreationMenu = false,
        const char* unpackLabel = nullptr,
        bool clipboardActions = false, bool canPaste = false,
        bool propertiesAction = false, bool openRequested = false) = 0;
    virtual EditorUiAssetCreateMenuResult AssetWindowContextMenu(bool canPaste) = 0;
    virtual EditorUiAssetItemMenuResult AssetItemContextMenu(const char* assetPath,
        bool canPackMeshes = false, bool canExtractMeshes = false,
        bool isDirectory = false, bool canPaste = false,
        bool canExtractModelAssets = false) = 0;
    virtual EditorUiTextEditResult RenameText(const char* label, char* buffer,
        size_t size, bool focus) = 0;
    virtual EditorUiPrefabMenuResult PrefabOverrideMenu(const void* id,
        bool hasOverrides, bool canPaste = false,
        bool propertiesAction = false, bool openRequested = false) = 0;
    virtual bool BeginChild(const char* id) = 0;
    virtual bool BeginChildRegion(const char* id, float)
    { return BeginChild(id); }
    virtual void EndChild() = 0;
    virtual bool IsItemDoubleClicked() const = 0;
    virtual bool IsAnyItemActive() const { return false; }
    virtual bool IsWindowBackgroundClicked() const = 0;
    virtual bool CopyShortcutPressed() const = 0;
    virtual bool CutShortcutPressed() const = 0;
    virtual bool PasteShortcutPressed() const = 0;
    virtual bool DeleteShortcutPressed() const = 0;
    virtual bool IsMultiSelectModifierDown() const { return false; }
    virtual bool IsRangeSelectModifierDown() const { return false; }
    virtual bool BeginDragDropSource() = 0;
    virtual void SetDragDropPayload(const char* type, const void* data, size_t size) = 0;
    virtual void EndDragDropSource() = 0;
    virtual EditorUiDragDropPayloadResult InspectDragDropPayload(const char* type) = 0;
    virtual EditorUiDragDropPayloadResult WindowDragDropTarget(const char* type) = 0;
    virtual void SetClipboardText(const char* text) = 0;
    virtual void ScrollToBottom() = 0;
    virtual bool BeginTabBar(const char* id) = 0;
    virtual void EndTabBar() = 0;
    virtual bool BeginTab(const char* label) = 0;
    virtual void EndTab() = 0;
    virtual bool BeginTable(const char* id, int columns) = 0;
    virtual void TableSetupColumn(const char* label) = 0;
    virtual void TableSetupCompactColumn(const char* label) = 0;
    virtual void TableHeadersRow() = 0;
    virtual void TableNextRow() = 0;
    virtual void TableNextColumn() = 0;
    virtual void EndTable() = 0;
    virtual bool BindingColumnHeader(const char* id, const char* label,
        bool canDelete) = 0;
    virtual bool AddBindingColumnHeader(const char* id) = 0;
    virtual bool KeyBindingInput(const char* id, const char* display,
        std::string* key, bool* control, bool* shift, bool* alt) = 0;
    virtual void CancelKeyBindingCapture() = 0;
    virtual void SetNextItemWidth(float width) = 0;
    virtual void Progress(float fraction, const char* overlay = nullptr) = 0;
    // Draws a reusable 10x10 percentage grid (1% per cell). Segments are laid
    // out in order so neighboring cells form category blocks.
    virtual void PercentageGrid(const char* id,
        const EditorUiPercentageSegment* segments, size_t segmentCount,
        float width = 0.f) = 0;
    virtual void UsageHistory(const char* id, const float* values, size_t count,
        float minimum, float maximum, EditorUiColor color,
        float width = 0.f, float height = 72.f) = 0;
    virtual float FrameRate() const = 0;
    virtual EditorUiViewportInput Viewport(void* texture, float aspectRatio, EditorUiColor letterboxColor) = 0;
    virtual void DrawViewportLine(EditorUiVec2 start, EditorUiVec2 end,
        EditorUiColor color, float thickness = 1.f) = 0;
    virtual void DrawViewportTriangle(EditorUiVec2 first, EditorUiVec2 second,
        EditorUiVec2 third, EditorUiColor color) = 0;
    // One fill: two triangles show a seam where they meet when see-through.
    virtual void DrawViewportQuad(const EditorUiVec2 (&corners)[4], EditorUiColor color) = 0;
    virtual void DrawViewportCircle(EditorUiVec2 center, float radius,
        EditorUiColor color, bool filled = true, float thickness = 1.f) = 0;
    virtual void DrawViewportText(EditorUiVec2 position, const char* text,
        EditorUiColor color) = 0;
    virtual EditorUiUvMapResult UvMapEditor(const char*, float*, size_t,
        const uint32_t*, size_t, int*, float)
    {
        return {};
    }
    virtual void FocusWindow(const char* title) = 0;
};
}

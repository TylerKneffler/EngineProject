#pragma once
#include "Editor/UI/IEditorUi.h"
#include <unordered_map>
#include <vector>

namespace Engine::Editor
{
enum class EditorPanelDockArea;

class ImGuiEditorUi final : public IEditorUi
{
public:
    void SetNextWindowRect(float x, float y, float width, float height) override;
    bool BeginViewportWindow(const char*, bool*) override;
    bool BeginWindow(const char*, bool*, bool) override; void EndWindow() override;
    bool CurrentWindowScreenRect(float&, float&, float&, float&) const override;
    bool BeginModal(const char*, bool) override;
    void EndModal() override;
    void CloseModal() override;
    bool BeginViewportOverlay(const char*, float, float) override;
    int ViewportSideTabs(const char*, const char* const*, int, int, float) override;
    bool BeginViewportHeader(const char*, float) override;
    bool EndViewportHeader() override;
    bool BeginViewportHeaderDropdown(const char*, const char*, float, float) override;
    void EndViewportHeaderDropdown() override;
    bool IsWindowFocused() const override;
    void WindowTitleTooltip(const char*) override;
    void PushId(const void*) override; void PushId(const char*) override; void PopId() override;
    bool Button(const char*, float, float) override;
    EditorUiBreadcrumbResult Breadcrumb(const char*, const char* const*, int) override;
    void Label(const char*) override;
    void DisabledLabel(const char*) override; void ColoredLabel(const char*, EditorUiColor) override;
    void BeginTextWrap() override; void EndTextWrap() override;
    void SameLine() override;
    void SameLineRight(float width) override;
    void Separator() override; void Spacing() override;
    void Indent(float) override; void Unindent(float) override;
    void SetNextItemMixedValue(bool mixed) override;
    bool Checkbox(const char*, bool*) override; bool InputText(const char*, char*, size_t) override;
    bool SearchInput(const char*, char*, size_t, const char*) override;
    bool InputTextSubmit(const char*, char*, size_t) override;
    void ReadOnlyTextBlock(const char*, const char*, bool, float) override;
    bool DragFloat(const char*, float*, float, float, float) override;
    bool DragFloat3(const char*, float*, float, float, float) override;
    bool ColorEdit3(const char*, float*) override; bool ColorEdit4(const char*, float*) override;
    bool SliderInt(const char*, int*, int, int) override;
    bool SliderFloat(const char*, float*, float, float) override;
    bool LodRangeSlider(const char*, float*, int, float,
        const char* const*) override;
    void BandStrip(const char*, const Band*, size_t, const Mark*, size_t) override;
    bool InputUInt(const char*, uint32_t*) override;
    void ValueLabel(const char*, const char*) override; bool CollapsingHeader(const char*, bool) override;
    bool PropertyGroupHeader(const char*, bool) override;
    bool ComponentHeader(EditorUiObjectIcon, const char*, bool) override;
    void SetNextComponentHeaderOpen(bool) override;
    void ScrollItemIntoView() override;
    bool TreeNode(const void*, const char*, bool, bool, bool) override; void TreePop() override;
    EditorUiObjectRowResult ObjectTreeRow(const void*,EditorUiObjectIcon,char*,size_t,bool*,bool,bool,bool,bool,int,bool,uint64_t,bool,uint8_t*,uint8_t) override;
    bool SkipObjectTreeRowIfClipped(const void*,bool,bool,bool&) override;
    void ObjectTreePop() override;
    EditorUiHierarchyDropResult HierarchyDropTarget(const char*) override;
    EditorUiHierarchyDropResult HierarchyBackgroundDropTarget(const char*) override;
    EditorUiObjectRowResult ObjectHeader(const void*,char*,size_t,bool*,bool) override;
    bool Selectable(const char*, bool, bool) override;
    EditorUiAssetTileResult AssetTile(const char*, const char*, void*, bool, float) override;
    float AvailableContentWidth() const override;
    bool IsRectVisible(float width,float height) const override;
    EditorUiContextMenuResult ContextMenu(const void*,const char*,const char*,bool,const char*,bool,bool,bool,bool) override;
    EditorUiAssetCreateMenuResult AssetWindowContextMenu(bool) override;
    EditorUiAssetItemMenuResult AssetItemContextMenu(const char*, bool, bool, bool, bool, bool) override;
    EditorUiTextEditResult RenameText(const char*,char*,size_t,bool) override;
    EditorUiPrefabMenuResult PrefabOverrideMenu(const void*,bool,bool,bool,bool) override;
    bool BeginChild(const char*) override; void EndChild() override;
    bool BeginChildRegion(const char*, float) override;
    bool IsItemHovered() const override; bool IsItemClicked() const override;
    bool IsItemDoubleClicked() const override; bool IsWindowBackgroundClicked() const override;
    bool IsAnyItemActive() const override;
    bool CopyShortcutPressed() const override; bool CutShortcutPressed() const override;
    bool PasteShortcutPressed() const override;
    bool DeleteShortcutPressed() const override;
    bool IsMultiSelectModifierDown() const override;
    bool IsRangeSelectModifierDown() const override;
    bool BeginDragDropSource() override; void SetDragDropPayload(const char*,const void*,size_t) override; void EndDragDropSource() override;
    bool BeginDragDropTarget() override; const void* AcceptDragDropPayload(const char*,size_t*) override; void EndDragDropTarget() override;
    // The editor's selection (the primary Hierarchy's), set by the panel host each frame.
    std::vector<Engine::Core::Object*> EditorSelection() const override
    { return m_editorSelection ? *m_editorSelection : std::vector<Engine::Core::Object*>{}; }
    void SetEditorSelection(const std::vector<Engine::Core::Object*>* selection) { m_editorSelection = selection; }
    EditorUiDragDropPayloadResult InspectDragDropPayload(const char*) override;
    EditorUiDragDropPayloadResult WindowDragDropTarget(const char*) override;
    void SetClipboardText(const char*) override; void ScrollToBottom() override;
    bool BeginTabBar(const char*) override; void EndTabBar() override;
    bool BeginTab(const char*) override; void EndTab() override;
    bool BeginTable(const char*, int) override; void TableSetupColumn(const char*) override;
    void TableSetupCompactColumn(const char*) override;
    void TableHeadersRow() override; void TableNextRow() override;
    void TableNextColumn() override; void EndTable() override;
    bool BindingColumnHeader(const char*, const char*, bool) override;
    bool AddBindingColumnHeader(const char*) override;
    bool KeyBindingInput(const char*, const char*, std::string*, bool*, bool*, bool*) override;
    void CancelKeyBindingCapture() override;
    void BeginDisabled(bool) override; void EndDisabled() override;
    bool Combo(const char*, int*, const char* const*, int) override;
    void SetNextItemWidth(float) override;
    void Tooltip(const char*) override; void Progress(float, const char*) override;
    void PercentageGrid(const char*, const EditorUiPercentageSegment*, size_t,
        float) override;
    void UsageHistory(const char*, const float*, size_t, float, float,
        EditorUiColor, float, float) override;
    float FrameRate() const override;
    void DrawImage(void*, float, float) override;
    void DrawImageRegion(void*, float, float, float, float, float, float) override;
    void DrawCircularImage(void*, float, EditorUiColor) override;
    EditorUiViewportInput Viewport(void*, float, EditorUiColor) override;
    void DrawViewportLine(EditorUiVec2, EditorUiVec2, EditorUiColor, float) override;
    void DrawViewportTriangle(EditorUiVec2, EditorUiVec2, EditorUiVec2, EditorUiColor) override;
    void DrawViewportQuad(const EditorUiVec2 (&corners)[4], EditorUiColor color) override;
    void DrawViewportCircle(EditorUiVec2, float, EditorUiColor, bool, float) override;
    void DrawViewportText(EditorUiVec2, const char*, EditorUiColor) override;
    EditorUiUvMapResult UvMapEditor(const char*, float*, size_t,
        const uint32_t*, size_t, int*, float) override;
    void FocusWindow(const char*) override;
    void DockWindowToArea(const char* title, EditorPanelDockArea area);
private:
    const std::vector<Engine::Core::Object*>* m_editorSelection = nullptr;
    bool BeginWindowWithFlags(const char*, bool*, bool, int flags);
    bool ConsumeMixedValue();
    bool m_nextItemMixed = false;
    std::vector<unsigned char> m_dropResultPayload;
    std::unordered_map<const void*, bool> m_objectTreeOpen;
    std::unordered_map<const void*, bool> m_objectHadChildren;
    EditorUiVec2 m_viewportScreenMin{};
    EditorUiVec2 m_viewportScreenMax{};
    void* m_capturedViewportTexture = nullptr;
    unsigned int m_bindingCaptureId = 0;
};
}

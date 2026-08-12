// ImGuiTexInspect, a texture inspector widget for dear imgui
// Simplified version without backend dependencies

//-------------------------------------------------------------------------
// [SECTION] INCLUDES
//-------------------------------------------------------------------------
#define IMGUI_DEFINE_MATH_OPERATORS
#include "imgui_tex_inspect.h"
#include "imgui_tex_inspect_internal.h"

#include "imgui.h"
#include "imgui_internal.h"

#if defined(_MSC_VER)
#pragma warning(disable : 4996) // 'sprintf' considered unsafe
#endif

namespace ImGuiTexInspect
{

//-------------------------------------------------------------------------
// [SECTION] GLOBAL STATE
//-------------------------------------------------------------------------

// Input mapping structure, default values listed in the comments.
struct InputMap
{
    ImGuiMouseButton PanButton; // LMB      enables panning when held
    InputMap();
};

InputMap::InputMap()
{
    PanButton = ImGuiMouseButton_Left;
}

// Settings configured via SetNextPanelOptions etc.
struct NextPanelSettings
{
    InspectorFlags ToSet = 0;
    InspectorFlags ToClear = 0;
};

// Main context / configuration structure for imgui_tex_inspect
struct Context
{
    InputMap                                    Input;                           // Input mapping config
    ImGuiStorage                                Inspectors;                      // All the inspectors we've seen
    Inspector *                                 CurrentInspector;                // Inspector currently being processed
    NextPanelSettings                           NextPanelOptions;                // Options configured for next inspector panel
    float                                       ZoomRate                 = 1.3f; // How fast mouse wheel affects zoom
    float                                       DefaultPanelHeight       = 600;  // Height of panel in pixels
    float                                       DefaultInitialPanelWidth = 600;  // Only applies when window first appears
};

Context *GContext = nullptr;

//-------------------------------------------------------------------------
// [SECTION] USER FUNCTIONS
//-------------------------------------------------------------------------

void Init()
{
    // Nothing to do here.  But there might be in a later version. So client code should still call it!
}

void Shutdown()
{
    // Nothing to do here.  But there might be in a later version. So client code should still call it!
}

Context *CreateContext()
{
    GContext = IM_NEW(Context);
    SetCurrentContext(GContext);
    return GContext;
}

void DestroyContext(Context *ctx)
{
    if (ctx == NULL)
    {
        ctx = GContext;
    }

    if (ctx == GContext)
    {
        GContext = NULL;
    }

    for (ImGuiStoragePair &pair : ctx->Inspectors.Data)
    {
        Inspector *inspector = (Inspector *)pair.val_p;
        if (inspector)
        {
            IM_DELETE(inspector);
        }
    }

    IM_DELETE(ctx);
}

void SetCurrentContext(Context *context)
{
    ImGuiTexInspect::GContext = context;
}

void SetNextPanelFlags(InspectorFlags setFlags, InspectorFlags clearFlags)
{
    SetFlag(GContext->NextPanelOptions.ToSet, setFlags);
    SetFlag(GContext->NextPanelOptions.ToClear, clearFlags);
}

bool BeginInspectorPanel(const char *title, ImTextureID texture, ImVec2 textureSize, InspectorFlags flags,
                         SizeIncludingBorder sizeIncludingBorder)
{
    const int borderWidth = 1;
    // Unpack size param.  It's in the SizeIncludingBorder structure just to make sure users know what they're requesting
    ImVec2 size = sizeIncludingBorder.Size;

    ImGuiWindow *window = ImGui::GetCurrentWindow();

    Context *ctx = GContext;

    const ImGuiID ID = window->GetID(title);
    const ImGuiIO &IO = ImGui::GetIO();

    // Create or find inspector
    bool justCreated = GetByKey(ctx, ID) == NULL;
    ctx->CurrentInspector = GetOrAddByKey(ctx, ID);
    Inspector *inspector = ctx->CurrentInspector;
    justCreated |= !inspector->Initialized;

    // Cache the basics
    inspector->ID = ID;
    inspector->Texture = texture;
    inspector->TextureSize = textureSize;
    inspector->Initialized = true;

    // Handle incoming flags. We keep special track of the 
    // newly set flags because somethings only take effect
    // the first time the flag is set.
    InspectorFlags newlySetFlags = ctx->NextPanelOptions.ToSet;
    if (justCreated)
    {
        SetFlag(newlySetFlags, flags);
    }
    SetFlag(inspector->Flags, newlySetFlags);
    ClearFlag(inspector->Flags, ctx->NextPanelOptions.ToClear);
    ClearFlag(newlySetFlags, ctx->NextPanelOptions.ToClear);
    ctx->NextPanelOptions = NextPanelSettings();

    // Calculate panel size
    ImVec2 contentRegionAvail = ImGui::GetContentRegionAvail();

    ImVec2 panelSize;
    // A size value of zero indicates we should use defaults
    if (justCreated)
    {
        panelSize = {size.x == 0 ? ImMax(ctx->DefaultInitialPanelWidth, contentRegionAvail.x) : size.x,
                     size.y == 0 ? contentRegionAvail.y : size.y};
    }
    else
    {
        panelSize = {size.x == 0 ? contentRegionAvail.x : size.x, size.y == 0 ? contentRegionAvail.y : size.y};
    }

    inspector->PanelSize = panelSize;
    ImVec2 availablePanelSize = panelSize - ImVec2(borderWidth, borderWidth) * 2;

    // Calculate minimum scale to ensure image never gets smaller than available space
    // This ensures the image always fills the viewport (either horizontally or vertically)
    float minScaleX = availablePanelSize.x / textureSize.x;
    float minScaleY = availablePanelSize.y / textureSize.y;
    float minScale = ImMin(minScaleX, minScaleY); // Use smaller scale to ensure image fits
    inspector->ScaleMin = ImVec2(minScale, minScale);
    
    // If current scale is below the new minimum, update it
    if (inspector->Scale.x < minScale || inspector->Scale.y < minScale)
    {
        inspector->Scale = ImVec2(minScale, minScale);
    }

    {
        // Possibly update scale
        float newScale = -1;
        if (HasFlag(newlySetFlags, InspectorFlags_FillVertical))
        {
            newScale = availablePanelSize.y / textureSize.y;
        }
        else if (HasFlag(newlySetFlags, InspectorFlags_FillHorizontal))
        {
            newScale = availablePanelSize.x / textureSize.x;
        }
        else if (justCreated)
        {
            newScale = 1;
        }

        if (newScale != -1)
        {
            inspector->Scale = ImVec2(newScale, newScale);
            SetPanPos(inspector, ImVec2(0.5f, 0.5f));
        }
    }

    RoundPanPos(inspector);

    ImVec2 textureSizePixels = inspector->Scale * textureSize;  // Size whole texture would appear on screen
    ImVec2 viewSizeUV = availablePanelSize / textureSizePixels; // Cropped size in terms of UV
    ImVec2 uv0 = inspector->PanPos - viewSizeUV * 0.5;
    ImVec2 uv1 = inspector->PanPos + viewSizeUV * 0.5;

    ImVec2 drawImageOffset{borderWidth, borderWidth};
    ImVec2 viewSize = availablePanelSize;

    /* Don't crop the texture to UV [0,1] range.  What you see outside this 
     * range will depend on API and texture properties */
    if (textureSizePixels.x < availablePanelSize.x)
    {
        // Not big enough to horizontally fill view
        viewSize.x = textureSizePixels.x;
        drawImageOffset.x = borderWidth + (availablePanelSize.x - textureSizePixels.x) * 0.5f;
    }

    if (textureSizePixels.y < availablePanelSize.y)
    {
        // Not big enough to vertically fill view
        viewSize.y = textureSizePixels.y;
        drawImageOffset.y = borderWidth + (availablePanelSize.y - textureSizePixels.y) * 0.5f;
    }
    uv0 = ImClamp(uv0, ImVec2(0, 0), ImVec2(1, 1));
    uv1 = ImClamp(uv1, ImVec2(0, 0), ImVec2(1, 1));

    inspector->ViewSize = viewSize;
    inspector->ViewSizeUV = viewSizeUV;

    /* BeginChild here will open up space inside the current window for a new 
     * child window. */
    if (ImGui::BeginChild(title, panelSize, false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoMove))
    {
        // See comment above
        ImGui::GetCurrentWindow()->ScrollMax.y = 1.0f;

        // Keep track of size of area that we draw for borders later
        inspector->PanelTopLeftPixel = ImGui::GetCursorScreenPos();
        ImGui::SetCursorPos(ImGui::GetCursorPos() + drawImageOffset);
        inspector->ViewTopLeftPixel = ImGui::GetCursorScreenPos();

        // Draw the image using standard ImGui with tint support
        // Use window background so white parts of image blend with theme, and apply tint to visible parts
        // Convert ImTextureID to ImTextureRef for ImGui 1.92+
        ImVec4 bg_col = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
        ImGui::ImageWithBg(ImTextureRef(texture), viewSize, uv0, uv1, bg_col, inspector->TintColor);

        /* Matrices for going back and forth between texel coordinates in the 
         * texture and screen coordinates based on where texture is drawn. 
         * Useful for hover etc. */
        inspector->TexelsToPixels = GetTexelsToPixels(inspector->ViewTopLeftPixel, viewSize, uv0, viewSizeUV, inspector->TextureSize);
        inspector->PixelsToTexels = inspector->TexelsToPixels.Inverse();

        ImVec2 mousePos = ImGui::GetMousePos();
        ImVec2 mousePosTexel = inspector->PixelsToTexels * mousePos;

        // Handle mouse input over the image
        if (ImGui::IsItemHovered())
        {
            ImVec2 mouseUV = (mousePosTexel) / textureSize;
            
            // Show texture coordinates on hover
            // if (mousePosTexel.x >= 0 && mousePosTexel.y >= 0 && mousePosTexel.x < textureSize.x && mousePosTexel.y < textureSize.y)
            // {
            //     char buffer[128];
            //     sprintf(buffer, "UV: (%.5f, %.5f)\nTexel: (%d, %d)", mouseUV.x, mouseUV.y, (int)mousePosTexel.x, (int)mousePosTexel.y);
            //     ImGui::SetTooltip("%s", buffer);
            // }

            // Handle panning
            if (ImGui::IsMouseDragging(ctx->Input.PanButton, 1.0f))
            {
                inspector->IsDragging = true;
                ImVec2 mouseDelta = ImGui::GetMouseDragDelta(ctx->Input.PanButton, 1.0f);
                ImGui::ResetMouseDragDelta(ctx->Input.PanButton);
                ImVec2 deltaUV = inspector->PixelsToTexels.Scale * mouseDelta;
                SetPanPos(inspector, inspector->PanPos - deltaUV / textureSize);
            }

            // Handle zooming
            float mouseWheel = IO.MouseWheel;
            if (mouseWheel != 0.0f)
            {
                float prevScale = inspector->Scale.y;
                float scale = inspector->Scale.y * (mouseWheel > 0 ? ctx->ZoomRate : 1.0f / ctx->ZoomRate);
                SetScale(inspector, ImVec2(inspector->PixelAspectRatio * scale, scale));
                SetPanPos(inspector, inspector->PanPos + (mouseUV - inspector->PanPos) * (1 - prevScale / scale));
            }
        }

        if (!ImGui::IsMouseDragging(ctx->Input.PanButton, 1.0f))
        {
            inspector->IsDragging = false;
        }

        return true;
    }
    else
    {
        return false;
    }
}

bool BeginInspectorPanel(const char *name, ImTextureID texture, ImVec2 textureSize, InspectorFlags flags)
{
    return BeginInspectorPanel(name, texture, textureSize, flags, SizeIncludingBorder{{0, 0}});
}

bool BeginInspectorPanel(const char *name, ImTextureID texture, ImVec2 textureSize, InspectorFlags flags, SizeExcludingBorder size)
{
    // Correct the size to include the border, but preserve 0 which has a special meaning
    return BeginInspectorPanel(name, texture, textureSize, flags,
                               SizeIncludingBorder{ImVec2{size.size.x == 0 ? 0 : size.size.x + 2, 
                                                          size.size.y == 0 ? 0 : size.size.y + 2}});
}

void EndInspectorPanel()
{
    Inspector *inspector = GContext->CurrentInspector;

    // Use theme-aware border colors instead of hardcoded cyan/magenta
    ImVec4 borderColorVec = ImGui::GetStyleColorVec4(ImGuiCol_Border);
    ImU32 borderColour = ImGui::ColorConvertFloat4ToU32(borderColorVec);
    
    // Draw outer border around whole inspector panel
    ImGui::GetWindowDrawList()->AddRect(inspector->PanelTopLeftPixel, inspector->PanelTopLeftPixel + inspector->PanelSize,
                                        borderColour);

    // Draw inner border around texture (slightly more visible)
    borderColorVec.w *= 1.5f; // Slightly more opaque for inner border
    ImU32 innerBorderColour = ImGui::ColorConvertFloat4ToU32(borderColorVec);
    ImGui::GetWindowDrawList()->AddRect(inspector->ViewTopLeftPixel - ImVec2(1, 1),
                                        inspector->ViewTopLeftPixel + inspector->ViewSize + ImVec2(1, 1), innerBorderColour);

    // Call custom draw callback if set
    if (inspector->CustomDrawCallback)
    {
        inspector->CustomDrawCallback(inspector, inspector->CustomDrawUserData);
    }

    ImGui::EndChild();
}

void ReleaseInspectorData(ImGuiID ID)
{
    Context *ctx = GContext;
    if (ID != 0)
    {
        Inspector *inspector = GetByKey(ctx, ID);
        if (inspector)
        {
            IM_DELETE(inspector);
            ctx->Inspectors.SetVoidPtr(ID, nullptr);
        }
    }
}

ImGuiID CurrentInspector_GetID()
{
    return GContext->CurrentInspector->ID;
}

void CurrentInspector_SetFlags(InspectorFlags toSet, InspectorFlags toClear)
{
    Inspector *inspector = GContext->CurrentInspector;
    SetFlag(inspector->Flags, toSet);
    ClearFlag(inspector->Flags, toClear);
}

void CurrentInspector_SetCustomDrawCallback(CustomDrawCallback callback, void* userData)
{
    Inspector *inspector = GContext->CurrentInspector;
    inspector->CustomDrawCallback = callback;
    inspector->CustomDrawUserData = userData;
}

void CurrentInspector_SetTintColor(const ImVec4& tintColor)
{
    Inspector *inspector = GContext->CurrentInspector;
    inspector->TintColor = tintColor;
}

void SetZoomRate(float rate)
{
    GContext->ZoomRate = rate;
}

//-------------------------------------------------------------------------
// [SECTION] Scaling and Panning
//-------------------------------------------------------------------------

void RoundPanPos(Inspector *inspector)
{
    /* Try to keep it so that the user cannot pan past the edge of the 
     * texture at all.*/
    ImVec2 absViewSizeUV = Abs(inspector->ViewSizeUV);
    inspector->PanPos = ImMax(inspector->PanPos - absViewSizeUV / 2, ImVec2(0, 0)) + absViewSizeUV / 2;
    inspector->PanPos = ImMin(inspector->PanPos + absViewSizeUV / 2, ImVec2(1, 1)) - absViewSizeUV / 2;

    /* If inspector->scale is 1 then we should ensure that pixels are aligned 
     * with texel centers to get pixel-perfect texture rendering*/
    ImVec2 topLeftSubTexel = inspector->PanPos * inspector->Scale * inspector->TextureSize - inspector->ViewSize * 0.5f;

    if (inspector->Scale.x >= 1)
    {
        topLeftSubTexel.x = Round(topLeftSubTexel.x);
    }
    if (inspector->Scale.y >= 1)
    {
        topLeftSubTexel.y = Round(topLeftSubTexel.y);
    }
    inspector->PanPos = (topLeftSubTexel + inspector->ViewSize * 0.5f) / (inspector->Scale * inspector->TextureSize);
}

void SetPanPos(Inspector *inspector, ImVec2 pos)
{
    inspector->PanPos = pos;
    RoundPanPos(inspector);
}

void SetScale(Inspector *inspector, ImVec2 scale)
{
    scale = ImClamp(scale, inspector->ScaleMin, inspector->ScaleMax);

    inspector->ViewSizeUV *= inspector->Scale / scale;
    inspector->Scale = scale;
}

void SetScale(Inspector *inspector, float scaleY)
{
    SetScale(inspector, ImVec2(scaleY * inspector->PixelAspectRatio, scaleY));
}

//-------------------------------------------------------------------------
// [SECTION] INSPECTOR MAP
//-------------------------------------------------------------------------

Inspector *GetByKey(const Context *ctx, ImGuiID key)
{
    return (Inspector *)ctx->Inspectors.GetVoidPtr(key);
}

Inspector *GetOrAddByKey(Context *ctx, ImGuiID key)
{
    Inspector *inspector = GetByKey(ctx, key);
    if (inspector)
    {
        return inspector;
    }
    else
    {
        inspector = IM_NEW(Inspector);
        ctx->Inspectors.SetVoidPtr(key, inspector);
        return inspector;
    }
}

//-------------------------------------------------------------------------
// [SECTION] INTERNAL FUNCTIONS
//-------------------------------------------------------------------------

/* GetTexelsToPixels 
 * Calculate a transform to convert from texel coordinates to screen pixel coordinates
 * */
Transform2D GetTexelsToPixels(ImVec2 screenTopLeft, ImVec2 screenViewSize, ImVec2 uvTopLeft, ImVec2 uvViewSize, ImVec2 textureSize)
{
    Transform2D result;
    result.Scale = screenViewSize / (uvViewSize * textureSize);
    result.Translate = screenTopLeft - result.Scale * (uvTopLeft * textureSize);
    return result;
}

} // namespace ImGuiTexInspect

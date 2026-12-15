#pragma once
#include "Game.h"
namespace tutorial
{
struct Building;
struct UiControl
{
    UiAction action;
    Vector2 position, size;
    std::string label;
    bool enabled = true;
    int choice = -1;
};

// ActivityJournalUi — transient record selection and independent list/body navigation.
class ActivityJournalUi
{
  public:
    static std::vector<UiControl> Controls();
    static void Draw();
    static void Select(int choice);
    static void TurnPage(int direction);
};

// ============================================================================
// Hud — shared display lifecycle
// ============================================================================
class Hud
{
  public:
    virtual ~Hud() = default;
    virtual void Draw() = 0;
    static void Render();
    static void OpenMenu(UiScreen screen);
    static void CloseMenu();
    static bool HandleKey(unsigned char key);
    static bool HandleSpecialKey(int key);
    static bool HandlePointer(int button, bool down);
    static void HandleMotion();
    static std::vector<UiControl> Controls();
    static void ExchangeSupply();
    static void DrawMedicalFade();
    // Every wrapped line belongs to a page; no content is replaced by an ellipsis.
    static std::vector<std::vector<std::string>> TextPages(const std::string &text, float width, int fontSize,
                                                           size_t linesPerPage);

  private:
    static void DrawNoticePanel();
    static void DrawDialogue();
    static void DrawVitals();
    static void DrawWeaponWheel();
    static void DrawObjective(const std::string &objective, const std::string &context);
    static void DrawActivityObjective(const std::string &fallbackContext);
    static void DrawInteraction(const std::string &label, const char *key = "E");
    static void DrawMenu();
    static void Activate(const UiControl &control, int direction = 1);
    friend class CityHud;
    friend class MineHud;
    friend class ChapterHud;
    friend class PlanetHud;
};

// ============================================================================
// MapHud — fixed 45-degree schematic maps, circular clipping and destination selection
// ============================================================================
class MapHud
{
  public:
    static MapRegion Region();
    static void DrawMinimap();
    static void DrawFullMap();
    static bool HandleClick(Vector2 canvasPoint, bool clear = false);
    static bool HandlePointer(int button, bool down, Vector2 canvasPoint);
    static void HandleMotion(Vector2 canvasPoint);
    static void OnMapOpened();
    // Shared by rendering and pointer input, so selection survives letterboxed windows.
    static Vector2 WorldToMap(Vector2 worldPoint, bool fullMap);
    static Vector2 MapToWorld(Vector2 canvasPoint, bool fullMap);
    static bool Contains(Vector2 canvasPoint, bool fullMap);
    static bool Zoom(int steps, Vector2 canvasPivot);
    static void Pan(Vector2 canvasDelta);
    static void ResetView(bool centerOnPlayer = false);
    static bool FocusTrackedObjective();
    static bool HandleMapKey(unsigned char key);
    static Vector2 PlanetToMap(const world::SurfacePoint &point, bool fullMap = true);
    static std::optional<world::SurfacePoint> PlanetAt(Vector2 canvasPoint);
};

// ============================================================================
// CityHud : Hud
// ============================================================================
class CityHud final : public Hud
{
  public:
    void Draw() override;

    static void DrawInteractionPrompt();
};

// ============================================================================
// MineHud : Hud
// ============================================================================
class MineHud final : public Hud
{
  public:
    void Draw() override;

  private:
    void DrawScanner();
};

// ============================================================================
// ChapterHud : Hud — objectives, field map and evidence journal
// ============================================================================
class ChapterHud final : public Hud
{
  public:
    void Draw() override;
    static void DrawJournal();
};

// ============================================================================
// PlanetHud : Hud — surface survey status and fixed schematic local maps
// ============================================================================
class PlanetHud final : public Hud
{
  public:
    void Draw() override;
    static void DrawMap(bool full = false);
};

} // namespace tutorial

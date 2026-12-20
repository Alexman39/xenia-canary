/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2023 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include <cmath>

#include "xenia/base/logging.h"
#include "xenia/base/platform.h"
#include "xenia/ui/host_ipc.h"
#include "xenia/ui/imgui_guest_notification.h"
#include "xenia/ui/imgui_drawer.h"
#include "xenia/ui/imgui_notification.h"
#include "xenia/ui/xbox_dash_icons.h"

#if XE_PLATFORM_WIN32
#include <playsoundapi.h>
#endif

DEFINE_string(notification_sound_path, "",
              "Path (including filename) to selected notification sound. Sound "
              "MUST be in wav format!",
              "General");

namespace xe {
namespace ui {

// The toast's look: Xenia's own, or hosted (xbox-dash), the 2012 console's
// as the dashboard draws it: a grey pill with a light 2px edge, measured from
// a recording (68px tall at 720p). Pushes two style vars and three colors.
static void PushToastStyle(float window_scale, float rounding,
                           const ImVec4& background, const ImVec4& border) {
  if (HostIpc::Get()) {
    const ImVec4 hosted_background(0.243f, 0.243f, 0.243f, 0.92f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 34.0f * window_scale);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 2.0f * window_scale);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, hosted_background);
    ImGui::PushStyleColor(ImGuiCol_Separator, hosted_background);
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.67f, 0.67f, 0.67f, 0.75f));
    return;
  }
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, rounding * window_scale);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,
                      ImGui::GetStyle().WindowBorderSize);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, background);
  ImGui::PushStyleColor(ImGuiCol_Separator, background);
  ImGui::PushStyleColor(ImGuiCol_Border, border);
}

ImGuiGuestNotification::ImGuiGuestNotification(ui::ImGuiDrawer* imgui_drawer,
                                               std::string& title,
                                               std::string& description,
                                               uint8_t user_index,
                                               uint8_t position_id)
    : ImGuiNotification(imgui_drawer, NotificationType::Guest, title,
                        description, user_index, position_id),
      current_stage_(NotificationStage::Awaiting),
      notification_draw_progress_(0.0f) {
  imgui_drawer->AddNotification(this);
}

ImGuiGuestNotification::~ImGuiGuestNotification() {}

// Hosted, the console's text: 20px at 720p in light grey (Xenia's own is
// 27.6px white)
float ImGuiGuestNotification::TextScale() const {
  return HostIpc::Get() ? 20.0f / default_font_size
                        : default_notification_text_scale;
}

ImVec4 ImGuiGuestNotification::TextColor() const {
  return HostIpc::Get() ? ImVec4(0.886f, 0.886f, 0.886f, 1.0f) : white_color;
}

void ImGuiGuestNotification::UpdateNotificationState() {
  switch (current_stage_) {
    case NotificationStage::Awaiting:
      // TODO(Gliniak): Implement delayed notifications.
      current_stage_ = NotificationStage::FazeIn;
      notification_draw_progress_ = 0.2f;
#if XE_PLATFORM_WIN32
      if (!cvars::notification_sound_path.empty()) {
        auto notification_sound_path = cvars::notification_sound_path;
        if (std::filesystem::exists(notification_sound_path)) {
          PlaySound(std::wstring(notification_sound_path.begin(),
                                 notification_sound_path.end())
                        .c_str(),
                    NULL,
                    SND_FILENAME | SND_NODEFAULT | SND_NOSTOP | SND_ASYNC);
        }
      }
#endif

      break;
    case NotificationStage::FazeIn: {
      SetCreationTime(Clock::QueryHostUptimeMillis());
      if (notification_draw_progress_ < 1.1f) {
        notification_draw_progress_ += 0.02f;
      }

      // Mimics a bit original console behaviour when it makes window a bit
      // longer for few frames then decreases size
      if (notification_draw_progress_ >= 1.1f) {
        current_stage_ = NotificationStage::Present;
        notification_draw_progress_ = 1.0f;
      }
      break;
    }
    case NotificationStage::Present:
      if (IsNotificationClosingTime()) {
        current_stage_ = NotificationStage::FazeOut;
      }
      break;
    case NotificationStage::FazeOut: {
      if (notification_draw_progress_ > 0.2f) {
        notification_draw_progress_ -= 0.02f;
      } else {
        current_stage_ = NotificationStage::Finished;
      }
      break;
    }
    default:
      break;
  }
}

// xbox-dash: the 2012 console's toast, matched to recordings of a real one.
// Bottom centre (where the dashboard's own toast sits, top at 590 of 720),
// whatever position the game asked for. It opens as the orb alone, widens to
// the right, then the text fades in; the orb inside the ring of light goes
// sphere -> black -> trophy -> black -> sphere ...; it closes the same way
// backwards. Times in ms; sizes at 720p.
namespace hosted_toast {
constexpr float kOrbIn = 120, kWiden = 250, kTextIn = 150;
constexpr float kShown = 5800, kClose = 450;
constexpr float kCycle = 3400;  // sphere, trophy
constexpr float kHeight = 68, kOrb = 56, kInset = 6, kTextGap = 14,
                kRightPad = 30, kTop = 590, kTextSize = 20, kBorder = 2;

float Clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
float EaseOut(float v) { v = Clamp01(v); return 1 - (1 - v) * (1 - v) * (1 - v); }
// 0 -> 1 between a and b
float Ramp(float t, float a, float b) { return Clamp01((t - a) / (b - a)); }

// the sphere's and trophy's opacity at t ms in the cycle
void OrbLayers(float t, float& sphere, float& trophy) {
  if (t < 900) {
    sphere = 1;
    trophy = 0;
    return;
  }
  const float p = std::fmod(t - 900, kCycle);
  sphere = p < 1300   ? 1
           : p < 3000 ? 1 - Ramp(p, 1300, 1500)
                      : Ramp(p, 3000, 3200);
  trophy = Ramp(p, 1600, 1800) * (1 - Ramp(p, 2700, 2900));
}
}  // namespace hosted_toast

bool ImGuiGuestNotification::DrawHosted(ImGuiIO& io) {
  using namespace hosted_toast;
  const uint64_t now = Clock::QueryHostUptimeMillis();
  if (!hosted_start_ms_) {
    hosted_start_ms_ = now;
  }
  const float t = float(now - hosted_start_ms_);
  if (t > kShown + kClose) {
    return false;
  }
  // closing runs the opening backwards
  const float u = t < kShown ? t : (kShown - t) / kClose * (kOrbIn + kWiden +
                                                             kTextIn) +
                                       kOrbIn + kWiden + kTextIn;
  const float orb_in = EaseOut(u / kOrbIn);
  const float widen = EaseOut((u - kOrbIn) / kWiden);
  const float text_in = Ramp(u, kOrbIn + kWiden, kOrbIn + kWiden + kTextIn);

  const ImVec2 screen = io.DisplaySize;
  const float s = std::fminf(screen.x / 1280.0f, screen.y / 720.0f);
  ImFont* font = io.Fonts->Fonts[0];
  const float text_size = kTextSize * s;
  // an XNotify toast has only a description; an achievement has both lines
  std::string text(GetTitle());
  if (!GetDescription().empty()) {
    text += text.empty() ? "" : "\n";
    text += GetDescription();
  }
  const ImVec2 text_extent =
      font->CalcTextSizeA(text_size, FLT_MAX, -1.0f, text.c_str());

  const float h = kHeight * s;
  const float full_w = (kInset + kOrb + kTextGap + kRightPad) * s + text_extent.x;
  const float w = h + (full_w - h) * widen;
  const ImVec2 p0(std::roundf(screen.x * 0.5f - full_w * 0.5f),
                  std::roundf(screen.y * 0.5f + (kTop - 360.0f) * s));
  const ImVec2 p1(p0.x + w, p0.y + h);

  ImDrawList* draw = ImGui::GetForegroundDrawList();
  const float alpha = orb_in;
  // the pill, with its light edge
  draw->AddRectFilled(p0, p1, ImGui::GetColorU32(ImVec4(0.243f, 0.243f, 0.243f, 0.94f * alpha)), h * 0.5f);
  draw->AddRect(p0, p1, ImGui::GetColorU32(ImVec4(0.55f, 0.55f, 0.55f, 0.8f * alpha)), h * 0.5f, 0, kBorder * s);

  // the orb: ring of light (the player's quadrant lit), then the layers
  const float orb = kOrb * s * (0.6f + 0.4f * orb_in);
  const ImVec2 c(p0.x + (kInset + kOrb * 0.5f) * s, p0.y + h * 0.5f);
  const ImVec2 o0(c.x - orb * 0.5f, c.y - orb * 0.5f), o1(c.x + orb * 0.5f, c.y + orb * 0.5f);
  auto layer = [&](ImmediateTexture* texture, float opacity) {
    if (texture && opacity > 0) {
      draw->AddImage(reinterpret_cast<ImTextureID>(texture), o0, o1, ImVec2(0, 0), ImVec2(1, 1),
                     ImGui::GetColorU32(ImVec4(1, 1, 1, opacity * alpha)));
    }
  };
  float sphere, trophy;
  OrbLayers(t, sphere, trophy);
  layer(GetDrawer()->GetNotificationIcon(GetUserIndex()), 1);
  layer(GetDrawer()->GetNotificationTexture(kXboxDashSphereLayer), sphere);
  layer(GetDrawer()->GetNotificationTexture(kXboxDashTrophyLayer), trophy);

  // the text, clipped to the pill while it widens
  if (text_in > 0) {
    const ImVec2 at(p0.x + (kInset + kOrb + kTextGap) * s, c.y - text_extent.y * 0.5f);
    draw->PushClipRect(p0, ImVec2(p1.x - h * 0.3f, p1.y), true);
    draw->AddText(font, text_size, at, ImGui::GetColorU32(ImVec4(0.92f, 0.92f, 0.92f, text_in)), text.c_str());
    draw->PopClipRect();
  }
  return true;
}

const ImVec2 ImGuiGuestNotification::CalculateNotificationSize(ImVec2 text_size,
                                                               float scale) {
  const ImVec2 result = ImVec2(floorf((default_notification_icon_size.x +
                                       default_notification_margin_size.x) *
                                      scale) +
                                   text_size.x,
                               floorf((default_notification_icon_size.y +
                                       default_notification_margin_size.y) *
                                      scale));

  return result;
}

void AchievementNotificationWindow::OnDraw(ImGuiIO& io) {
  if (HostIpc::Get()) {
    if (!DrawHosted(io)) {
      delete this;
    }
    return;
  }
  UpdateNotificationState();

  if (IsNotificationExpired()) {
    delete this;
    return;
  }

  const std::string_view longest_notification_text_line =
      GetTitle().size() > GetDescription().size() ? GetTitle()
                                                  : GetDescription();

  const ImVec2 screen_size = io.DisplaySize;
  const float window_scale =
      std::fminf(screen_size.x / default_drawing_resolution.x,
                 screen_size.y / default_drawing_resolution.y);
  const float font_scale = default_font_size / io.Fonts->Fonts[0]->FontSize;
  const ImVec2 text_size = io.Fonts->Fonts[0]->CalcTextSizeA(
      default_font_size * TextScale() * window_scale,
      FLT_MAX, -1.0f, longest_notification_text_line.data());

  const ImVec2 final_notification_size =
      CalculateNotificationSize(text_size, window_scale);

  const ImVec2 notification_position = CalculateNotificationScreenPosition(
      screen_size, final_notification_size, GetPositionId());

  if (std::isnan(notification_position.x) ||
      std::isnan(notification_position.y)) {
    return;
  }

  ImVec2 current_notification_size = final_notification_size;
  current_notification_size.x *= notification_draw_progress_;
  current_notification_size.x = floorf(current_notification_size.x);

  // Initialize position and window size
  ImGui::SetNextWindowSize(current_notification_size);
  ImGui::SetNextWindowPos(notification_position);

  // Set new window style before drawing window
  PushToastStyle(window_scale, default_notification_rounding,
                 default_notification_background_color,
                 default_notification_border_color);

  ImGui::Begin("Notification Window", NULL, NOTIFY_TOAST_FLAGS);
  {
    ImGui::SetWindowFontScale(TextScale() * font_scale * window_scale);
    // Set offset to image to prevent it from being right on border.
    ImGui::SetCursorPos(ImVec2(final_notification_size.x * 0.005f,
                               final_notification_size.y * 0.05f));
    // Elements of window
    ImGui::Image(reinterpret_cast<ImTextureID>(
                     GetDrawer()->GetNotificationIcon(GetUserIndex())),
                 ImVec2(default_notification_icon_size.x * window_scale,
                        default_notification_icon_size.y * window_scale));

    ImGui::SameLine();
    if (notification_draw_progress_ > 0.5f) {
      ImGui::TextColored(TextColor(), "%s", GetNotificationText().data());
    }
  }
  // Restore previous style
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor(3);

  ImGui::End();
}

void XNotifyWindow::OnDraw(ImGuiIO& io) {
  if (HostIpc::Get()) {
    if (!DrawHosted(io)) {
      delete this;
    }
    return;
  }
  UpdateNotificationState();

  if (IsNotificationExpired()) {
    delete this;
    return;
  }

  const std::string_view longest_notification_text_line =
      GetTitle().size() > GetDescription().size() ? GetTitle()
                                                  : GetDescription();

  const ImVec2 screen_size = io.DisplaySize;
  const float window_scale =
      std::fminf(screen_size.x / default_drawing_resolution.x,
                 screen_size.y / default_drawing_resolution.y);
  const float font_scale = default_font_size / io.Fonts->Fonts[0]->FontSize;
  const ImVec2 text_size = io.Fonts->Fonts[0]->CalcTextSizeA(
      default_font_size * TextScale() * window_scale,
      FLT_MAX, -1.0f, longest_notification_text_line.data());

  const ImVec2 final_notification_size =
      CalculateNotificationSize(text_size, window_scale);

  const ImVec2 notification_position = CalculateNotificationScreenPosition(
      screen_size, final_notification_size, GetPositionId());

  if (std::isnan(notification_position.x) ||
      std::isnan(notification_position.y)) {
    return;
  }

  ImVec2 current_notification_size = final_notification_size;
  current_notification_size.x *= notification_draw_progress_;
  current_notification_size.x = floorf(current_notification_size.x);

  // Initialize position and window size
  ImGui::SetNextWindowSize(current_notification_size);
  ImGui::SetNextWindowPos(notification_position);

  // Set new window style before drawing window
  PushToastStyle(window_scale, default_notification_rounding,
                 default_notification_background_color,
                 default_notification_border_color);

  ImGui::Begin("Notification Window", NULL, NOTIFY_TOAST_FLAGS);
  {
    ImGui::SetWindowFontScale(TextScale() * font_scale * window_scale);
    // Set offset to image to prevent it from being right on border.
    ImGui::SetCursorPos(ImVec2(final_notification_size.x * 0.005f,
                               final_notification_size.y * 0.05f));
    // Elements of window
    ImGui::Image(reinterpret_cast<ImTextureID>(
                     GetDrawer()->GetNotificationIcon(GetUserIndex())),
                 ImVec2(default_notification_icon_size.x * window_scale,
                        default_notification_icon_size.y * window_scale));

    // Set offset to image to prevent it from being right on border.
    // ImGui::SetCursorPos(ImVec2(final_notification_size.x * 0.1f,
    //                           final_notification_size.y * 0.2f));

    ImGui::SameLine();
    if (notification_draw_progress_ > 0.5f) {
      ImGui::TextColored(TextColor(), "%s", GetDescription().data());
    }
  }
  // Restore previous style
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor(3);

  ImGui::End();
}

}  // namespace ui
}  // namespace xe

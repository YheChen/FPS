#include "engine/platform/window.h"

#include <SDL3/SDL.h>
#include "engine/rendering/gl.h"

#include <array>
#include <cstddef>
#include <utility>

#include "engine/core/log.h"
#include "engine/debug/imgui_layer.h"

namespace eng {

namespace {

// Maps the SDL scancodes we care about onto engine keys.
std::optional<Key> translate_scancode(SDL_Scancode scancode) {
    if (scancode >= SDL_SCANCODE_A && scancode <= SDL_SCANCODE_Z) {
        return static_cast<Key>(static_cast<int>(Key::A) + static_cast<int>(scancode) -
                                SDL_SCANCODE_A);
    }
    if (scancode >= SDL_SCANCODE_1 && scancode <= SDL_SCANCODE_0) {
        return static_cast<Key>(static_cast<int>(Key::Num1) + static_cast<int>(scancode) -
                                SDL_SCANCODE_1);
    }
    switch (scancode) {
        case SDL_SCANCODE_SPACE:
            return Key::Space;
        case SDL_SCANCODE_LSHIFT:
            return Key::LeftShift;
        case SDL_SCANCODE_RSHIFT:
            return Key::RightShift;
        case SDL_SCANCODE_LCTRL:
            return Key::LeftControl;
        case SDL_SCANCODE_RCTRL:
            return Key::RightControl;
        case SDL_SCANCODE_LALT:
            return Key::LeftAlt;
        case SDL_SCANCODE_RALT:
            return Key::RightAlt;
        case SDL_SCANCODE_UP:
            return Key::Up;
        case SDL_SCANCODE_DOWN:
            return Key::Down;
        case SDL_SCANCODE_LEFT:
            return Key::Left;
        case SDL_SCANCODE_RIGHT:
            return Key::Right;
        case SDL_SCANCODE_TAB:
            return Key::Tab;
        case SDL_SCANCODE_BACKSPACE:
            return Key::Backspace;
        case SDL_SCANCODE_CAPSLOCK:
            return Key::CapsLock;
        case SDL_SCANCODE_ESCAPE:
            return Key::Escape;
        case SDL_SCANCODE_RETURN:
            return Key::Enter;
        case SDL_SCANCODE_F1:
            return Key::F1;
        case SDL_SCANCODE_F2:
            return Key::F2;
        case SDL_SCANCODE_F3:
            return Key::F3;
        default:
            return std::nullopt;
    }
}

std::optional<MouseButton> translate_mouse_button(Uint8 button) {
    switch (button) {
        case SDL_BUTTON_LEFT:
            return MouseButton::Left;
        case SDL_BUTTON_RIGHT:
            return MouseButton::Right;
        case SDL_BUTTON_MIDDLE:
            return MouseButton::Middle;
        case SDL_BUTTON_X1:
            return MouseButton::X1;
        case SDL_BUTTON_X2:
            return MouseButton::X2;
        default:
            return std::nullopt;
    }
}

FingerPhase finger_phase(Uint32 type) {
    switch (type) {
        case SDL_EVENT_FINGER_DOWN:
            return FingerPhase::Down;
        case SDL_EVENT_FINGER_MOTION:
            return FingerPhase::Motion;
        case SDL_EVENT_FINGER_UP:
            return FingerPhase::Up;
        default:
            return FingerPhase::Cancel;
    }
}

constexpr std::array kPadButtons{
    std::pair{SDL_GAMEPAD_BUTTON_SOUTH, PadButton::A},
    std::pair{SDL_GAMEPAD_BUTTON_EAST, PadButton::B},
    std::pair{SDL_GAMEPAD_BUTTON_WEST, PadButton::X},
    std::pair{SDL_GAMEPAD_BUTTON_NORTH, PadButton::Y},
    std::pair{SDL_GAMEPAD_BUTTON_LEFT_STICK, PadButton::LeftStick},
    std::pair{SDL_GAMEPAD_BUTTON_RIGHT_STICK, PadButton::RightStick},
    std::pair{SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, PadButton::LB},
    std::pair{SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, PadButton::RB},
    std::pair{SDL_GAMEPAD_BUTTON_DPAD_UP, PadButton::Up},
    std::pair{SDL_GAMEPAD_BUTTON_DPAD_DOWN, PadButton::Down},
    std::pair{SDL_GAMEPAD_BUTTON_DPAD_LEFT, PadButton::Left},
    std::pair{SDL_GAMEPAD_BUTTON_DPAD_RIGHT, PadButton::Right},
    std::pair{SDL_GAMEPAD_BUTTON_START, PadButton::Start},
    std::pair{SDL_GAMEPAD_BUTTON_BACK, PadButton::Back},
};

constexpr std::array kPadAxes{
    std::pair{SDL_GAMEPAD_AXIS_LEFTX, PadAxis::LeftX},
    std::pair{SDL_GAMEPAD_AXIS_LEFTY, PadAxis::LeftY},
    std::pair{SDL_GAMEPAD_AXIS_RIGHTX, PadAxis::RightX},
    std::pair{SDL_GAMEPAD_AXIS_RIGHTY, PadAxis::RightY},
    std::pair{SDL_GAMEPAD_AXIS_LEFT_TRIGGER, PadAxis::LT},
    std::pair{SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, PadAxis::RT},
};

float normalized_axis(Sint16 value) {
    return static_cast<float>(value) / (value < 0 ? 32768.0f : 32767.0f);
}

// SDL sends ADDED for already connected pads at subsystem startup. Keep the
// first controller until it disconnects, then pick another if available.
SDL_Gamepad* open_gamepad() {
    int count = 0;
    auto* ids = SDL_GetGamepads(&count);
    SDL_Gamepad* gamepad = nullptr;
    for (int i = 0; i < count && !gamepad; ++i)
        gamepad = SDL_OpenGamepad(ids[i]);
    SDL_free(ids);
    return gamepad;
}

}  // namespace

std::optional<Window> Window::create(const WindowConfig& config) {
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        log::error("SDL_InitSubSystem(VIDEO) failed: {}", SDL_GetError());
        return std::nullopt;
    }

#if defined(__EMSCRIPTEN__)
    // WebGL 2 == OpenGL ES 3.0. The browser provides the context.
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
#else
    // OpenGL 4.1 core: the highest version available on macOS (ADR 0003).
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
#endif
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);

    Window window;
    window.window_ =
        SDL_CreateWindow(config.title.c_str(), config.width, config.height,
                         SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (window.window_ == nullptr) {
        log::error("SDL_CreateWindow failed: {}", SDL_GetError());
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        return std::nullopt;
    }

    window.gl_context_ = SDL_GL_CreateContext(window.window_);
    if (window.gl_context_ == nullptr) {
        log::error("SDL_GL_CreateContext failed: {}", SDL_GetError());
        SDL_DestroyWindow(window.window_);
        window.window_ = nullptr;
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        return std::nullopt;
    }

#if !defined(__EMSCRIPTEN__)
    // WebGL functions are provided by the browser; only desktop needs a loader.
    if (gladLoadGL(reinterpret_cast<GLADloadfunc>(SDL_GL_GetProcAddress)) == 0) {
        log::error("gladLoadGL failed: could not load OpenGL functions");
        return std::nullopt;  // destructor cleans up window/context
    }
#endif

    if (!SDL_GL_SetSwapInterval(config.vsync ? 1 : 0)) {
        log::warn("SDL_GL_SetSwapInterval failed: {}", SDL_GetError());
    }

    SDL_GetWindowSizeInPixels(window.window_, &window.width_px_, &window.height_px_);

    // The Gamepad API may be unavailable in a browser or embedded frame.
    window.gamepad_initialized_ = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    if (!window.gamepad_initialized_)
        log::warn("Gamepad input unavailable: {}", SDL_GetError());

    log::info("Window created: {}x{} px, OpenGL {} ({})", window.width_px_, window.height_px_,
              reinterpret_cast<const char*>(glGetString(GL_VERSION)),
              reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
    return window;
}

Window::~Window() {
    if (gamepad_ != nullptr)
        SDL_CloseGamepad(gamepad_);
    if (gamepad_initialized_)
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    if (gl_context_ != nullptr) {
        SDL_GL_DestroyContext(static_cast<SDL_GLContext>(gl_context_));
    }
    if (window_ != nullptr) {
        SDL_DestroyWindow(window_);
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }
}

Window::Window(Window&& other) noexcept
    : window_(std::exchange(other.window_, nullptr)),
      gamepad_(std::exchange(other.gamepad_, nullptr)),
      gamepad_initialized_(std::exchange(other.gamepad_initialized_, false)),
      gl_context_(std::exchange(other.gl_context_, nullptr)),
      width_px_(other.width_px_),
      height_px_(other.height_px_),
      touch_controls_(other.touch_controls_) {}

Window& Window::operator=(Window&& other) noexcept {
    if (this != &other) {
        Window incoming(std::move(other));
        std::swap(window_, incoming.window_);
        std::swap(gamepad_, incoming.gamepad_);
        std::swap(gamepad_initialized_, incoming.gamepad_initialized_);
        std::swap(gl_context_, incoming.gl_context_);
        std::swap(width_px_, incoming.width_px_);
        std::swap(height_px_, incoming.height_px_);
        std::swap(touch_controls_, incoming.touch_controls_);
    }
    return *this;
}

bool Window::poll(InputState& input, ImGuiLayer* imgui) {
    input.begin_frame();
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (imgui != nullptr) {
            imgui->process_event(event);
        }
        switch (event.type) {
            case SDL_EVENT_QUIT:
                return false;
            case SDL_EVENT_GAMEPAD_ADDED:
            case SDL_EVENT_GAMEPAD_REMOVED:
                if (gamepad_ && !SDL_GamepadConnected(gamepad_)) {
                    SDL_CloseGamepad(gamepad_);
                    gamepad_ = nullptr;
                    input.apply_gamepad(false);
                }
                if (!gamepad_ && gamepad_initialized_) {
                    gamepad_ = open_gamepad();
                    input.apply_gamepad(gamepad_ != nullptr);
                }
                break;
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            case SDL_EVENT_GAMEPAD_BUTTON_UP:
                if (gamepad_ && event.gbutton.which == SDL_GetGamepadID(gamepad_)) {
                    for (const auto& [sdl, button] : kPadButtons) {
                        if (event.gbutton.button == sdl)
                            input.apply_button(button, event.gbutton.down);
                    }
                }
                break;
            case SDL_EVENT_GAMEPAD_AXIS_MOTION:
                if (gamepad_ && event.gaxis.which == SDL_GetGamepadID(gamepad_)) {
                    for (const auto& [sdl, axis] : kPadAxes) {
                        if (event.gaxis.axis == sdl)
                            input.apply_axis(axis, normalized_axis(event.gaxis.value));
                    }
                }
                break;
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP:
                if (!event.key.repeat) {
                    if (const auto key = translate_scancode(event.key.scancode)) {
                        input.apply_key(*key, event.key.down);
                    }
                }
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (!touch_controls_ || event.motion.which != SDL_TOUCH_MOUSEID)
                    input.apply_mouse_delta(event.motion.xrel, event.motion.yrel);
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                if (!touch_controls_ || event.wheel.which != SDL_TOUCH_MOUSEID) {
                    const auto steps = event.wheel.integer_y;
                    input.apply_mouse_wheel(
                        event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -steps : steps);
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (touch_controls_ && event.button.which == SDL_TOUCH_MOUSEID)
                    break;
                if (const auto button = translate_mouse_button(event.button.button)) {
                    input.apply_mouse_button(*button, event.button.down);
                }
                break;
            case SDL_EVENT_FINGER_DOWN:
            case SDL_EVENT_FINGER_MOTION:
            case SDL_EVENT_FINGER_UP:
            case SDL_EVENT_FINGER_CANCELED:
                if (touch_controls_ && event.tfinger.touchID != SDL_MOUSE_TOUCHID) {
                    const auto& finger = event.tfinger;
                    input.apply_finger(
                        {finger.fingerID, finger_phase(event.type), finger.x, finger.y});
                }
                break;
            case SDL_EVENT_WINDOW_FOCUS_GAINED:
                input.apply_focus(true);
                break;
            case SDL_EVENT_WINDOW_FOCUS_LOST:
            case SDL_EVENT_WINDOW_HIDDEN:
                input.apply_focus(false);
                if (touch_controls_)
                    input.apply_finger({0, FingerPhase::CancelAll, 0.0f, 0.0f});
                break;
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                SDL_GetWindowSizeInPixels(window_, &width_px_, &height_px_);
                break;
            default:
                break;
        }
    }
    // Events retain short taps between draws. Polling also recovers buttons
    // held when a pad was opened or remapped.
    if (gamepad_) {
        for (const auto& [sdl, button] : kPadButtons)
            input.apply_button(button, SDL_GetGamepadButton(gamepad_, sdl));
        for (const auto& [sdl, axis] : kPadAxes)
            input.apply_axis(axis, normalized_axis(SDL_GetGamepadAxis(gamepad_, sdl)));
    }
    return true;
}

void Window::swap() {
    SDL_GL_SwapWindow(window_);
}

float Window::aspect() const {
    return height_px_ > 0 ? static_cast<float>(width_px_) / static_cast<float>(height_px_) : 1.0f;
}

void Window::set_relative_mouse(bool enabled) {
    if (!SDL_SetWindowRelativeMouseMode(window_, enabled && !touch_controls_)) {
        log::warn("SDL_SetWindowRelativeMouseMode failed: {}", SDL_GetError());
    }
}

bool Window::relative_mouse() const {
    return SDL_GetWindowRelativeMouseMode(window_);
}

}  // namespace eng

#include "input.h"
#include "GameTuning.h"
#include "DebugTuningOverlay.h"
#include "Application.h"
#if defined(_DEBUG)
#include "../../Tools/Validation/MotionPauseReviewInput.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include <winrt/base.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Gaming.Input.h>

#pragma comment(lib, "windowsapp.lib")

using namespace winrt::Windows::Gaming::Input;

namespace
{
	bool g_WindowsGamingInputReady = false;
	bool g_OwnsWinRtApartment = false;
	Gamepad g_ActiveWindowsGamepad{ nullptr };
	HANDLE g_DualSenseHidDevice = nullptr;
	XINPUT_STATE g_DualSenseHidState{};
	bool g_RawGamepadRegistered = false;

	bool RightTriggerDown(const XINPUT_STATE& state)
	{
		// DualSense R2 and Xbox RT are normalized to this same byte range.
		// Match the existing scene/focus input suppression threshold.
		return state.Gamepad.bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
	}

	SHORT ToThumbValue(float value)
	{
		const float clamped = std::clamp(value, -1.0f, 1.0f);
		return static_cast<SHORT>(clamped >= 0.0f ? clamped * 32767.0f : clamped * 32768.0f);
	}

	BYTE ToTriggerValue(float value)
	{
		return static_cast<BYTE>(std::clamp(value, 0.0f, 1.0f) * 255.0f);
	}

	float RawAxisValue01(const std::vector<double>& axes, std::size_t index)
	{
		if (index >= axes.size()) return 0.5f;
		return std::clamp(static_cast<float>(axes[index]), 0.0f, 1.0f);
	}

	float RawStickAxisValue(const std::vector<double>& axes, std::size_t index)
	{
		// RawGameController axes are 0..1. Recenter sticks so 0.5 becomes 0.
		return RawAxisValue01(axes, index) * 2.0f - 1.0f;
	}

	float RawTriggerAxisValue(const std::vector<double>& axes, std::size_t index)
	{
		if (index >= axes.size()) return 0.0f;
		return std::clamp(static_cast<float>(axes[index]), 0.0f, 1.0f);
	}

	void SetRawButton(const bool* buttons, std::size_t count, std::size_t index, WORD mask, WORD& output)
	{
		if (index < count && buttons[index]) output |= mask;
	}

	WORD ButtonMaskFromLabel(GameControllerButtonLabel label)
	{
		switch (label)
		{
		case GameControllerButtonLabel::Cross:
		case GameControllerButtonLabel::XboxA: return XINPUT_A;
		case GameControllerButtonLabel::Circle:
		case GameControllerButtonLabel::XboxB: return XINPUT_B;
		case GameControllerButtonLabel::Square:
		case GameControllerButtonLabel::XboxX: return XINPUT_X;
		case GameControllerButtonLabel::Triangle:
		case GameControllerButtonLabel::XboxY: return XINPUT_Y;
		case GameControllerButtonLabel::LeftBumper:
		case GameControllerButtonLabel::XboxLeftBumper: return XINPUT_LEFT_SHOULDER;
		case GameControllerButtonLabel::RightBumper:
		case GameControllerButtonLabel::XboxRightBumper: return XINPUT_RIGHT_SHOULDER;
		case GameControllerButtonLabel::LeftStickButton:
		case GameControllerButtonLabel::XboxLeftStickButton: return XINPUT_LEFT_THUMB;
		case GameControllerButtonLabel::RightStickButton:
		case GameControllerButtonLabel::XboxRightStickButton: return XINPUT_RIGHT_THUMB;
		case GameControllerButtonLabel::Options:
		case GameControllerButtonLabel::Start:
		case GameControllerButtonLabel::Menu:
		case GameControllerButtonLabel::XboxStart:
		case GameControllerButtonLabel::XboxMenu: return XINPUT_START;
		case GameControllerButtonLabel::Share:
		case GameControllerButtonLabel::Back:
		case GameControllerButtonLabel::View:
		case GameControllerButtonLabel::XboxBack:
		case GameControllerButtonLabel::XboxView: return XINPUT_BACK;
		case GameControllerButtonLabel::Up:
		case GameControllerButtonLabel::XboxUp: return XINPUT_UP;
		case GameControllerButtonLabel::Down:
		case GameControllerButtonLabel::XboxDown: return XINPUT_DOWN;
		case GameControllerButtonLabel::Left:
		case GameControllerButtonLabel::XboxLeft: return XINPUT_LEFT;
		case GameControllerButtonLabel::Right:
		case GameControllerButtonLabel::XboxRight: return XINPUT_RIGHT;
		default: return 0;
		}
	}

	void SetDPadSwitch(GameControllerSwitchPosition position, WORD& buttons)
	{
		switch (position)
		{
		case GameControllerSwitchPosition::Up:
			buttons |= XINPUT_UP;
			break;
		case GameControllerSwitchPosition::UpRight:
			buttons |= XINPUT_UP | XINPUT_RIGHT;
			break;
		case GameControllerSwitchPosition::Right:
			buttons |= XINPUT_RIGHT;
			break;
		case GameControllerSwitchPosition::DownRight:
			buttons |= XINPUT_DOWN | XINPUT_RIGHT;
			break;
		case GameControllerSwitchPosition::Down:
			buttons |= XINPUT_DOWN;
			break;
		case GameControllerSwitchPosition::DownLeft:
			buttons |= XINPUT_DOWN | XINPUT_LEFT;
			break;
		case GameControllerSwitchPosition::Left:
			buttons |= XINPUT_LEFT;
			break;
		case GameControllerSwitchPosition::UpLeft:
			buttons |= XINPUT_UP | XINPUT_LEFT;
			break;
		case GameControllerSwitchPosition::Center:
		default:
			break;
		}
	}

	bool DecodeDualSenseHid(const BYTE* data, std::size_t size, XINPUT_STATE& state)
	{
		if (size == 0) return false;
		// USB and full Bluetooth reports share the gameplay payload after their headers.
		const bool fullBluetooth = data[0] == 0x31 && size == 78;
		const bool usb = data[0] == 0x01 && size == 64;
		const bool simpleBluetooth = data[0] == 0x01 && (size == 10 || size == 78);
		if (!fullBluetooth && !usb && !simpleBluetooth) return false;
		const BYTE* controls = data + (fullBluetooth ? 2 : 1);
		const auto axis = [](BYTE value) { return (static_cast<float>(value) - 127.5f) / 127.5f; };
		auto& pad = state.Gamepad;
		pad = {};
		pad.sThumbLX = ToThumbValue(axis(controls[0]));
		pad.sThumbLY = ToThumbValue(-axis(controls[1]));
		pad.sThumbRX = ToThumbValue(axis(controls[2]));
		pad.sThumbRY = ToThumbValue(-axis(controls[3]));
		pad.bLeftTrigger = controls[simpleBluetooth ? 7 : 4];
		pad.bRightTrigger = controls[simpleBluetooth ? 8 : 5];
		const BYTE face = controls[simpleBluetooth ? 4 : 7];
		const BYTE buttons = controls[simpleBluetooth ? 5 : 8];
		constexpr WORD faces[]{ XINPUT_X, XINPUT_A, XINPUT_B, XINPUT_Y };
		constexpr WORD shoulderAndMenu[]{ XINPUT_LEFT_SHOULDER, XINPUT_RIGHT_SHOULDER, 0, 0,
			XINPUT_BACK, XINPUT_START, XINPUT_LEFT_THUMB, XINPUT_RIGHT_THUMB };
		for (int i = 0; i < 4; ++i) if (face & (0x10 << i)) pad.wButtons |= faces[i];
		for (int i = 0; i < 8; ++i) if (buttons & (1 << i)) pad.wButtons |= shoulderAndMenu[i];
		constexpr GameControllerSwitchPosition hat[]{ GameControllerSwitchPosition::Up,
			GameControllerSwitchPosition::UpRight, GameControllerSwitchPosition::Right,
			GameControllerSwitchPosition::DownRight, GameControllerSwitchPosition::Down,
			GameControllerSwitchPosition::DownLeft, GameControllerSwitchPosition::Left,
			GameControllerSwitchPosition::UpLeft };
		if ((face & 0x0f) < std::size(hat)) SetDPadSwitch(hat[face & 0x0f], pad.wButtons);
		++state.dwPacketNumber;
		return true;
	}

	bool TryPollDualSenseRaw(XINPUT_STATE& state, std::string& deviceName)
	{
		if (!g_WindowsGamingInputReady) return false;
		try
		{
			for (const RawGameController& controller : RawGameController::RawGameControllers())
			{
				// Sony Interactive Entertainment: DualSense and DualSense Edge.
				if (controller.HardwareVendorId() != 0x054c) continue;
				const std::uint16_t productId = controller.HardwareProductId();
				if (productId != 0x0ce6 && productId != 0x0df2) continue;

				const std::size_t buttonCount = controller.ButtonCount();
				const std::size_t switchCount = controller.SwitchCount();
				const std::size_t axisCount = controller.AxisCount();
				auto buttonValues = std::make_unique<bool[]>((std::max)(buttonCount, std::size_t(1)));
				std::vector<GameControllerSwitchPosition> switchValues(switchCount);
				std::vector<double> axisValues(axisCount);

				controller.GetCurrentReading(
					winrt::array_view<bool>(buttonValues.get(), buttonValues.get() + buttonCount),
					winrt::array_view<GameControllerSwitchPosition>(switchValues),
					winrt::array_view<double>(axisValues));

				state = {};
				state.Gamepad.sThumbLX = ToThumbValue(RawStickAxisValue(axisValues, 0));
				state.Gamepad.sThumbLY = ToThumbValue(-RawStickAxisValue(axisValues, 1));
				// DualSense RawGameController layout: LX, LY, RX, L2, R2, RY.
				// Axis 3 is not Right-Y; using it made horizontal camera work while Pitch stayed unchanged.
				state.Gamepad.sThumbRX = ToThumbValue(RawStickAxisValue(axisValues, 2));
				state.Gamepad.sThumbRY = ToThumbValue(-RawStickAxisValue(axisValues, 5));
				state.Gamepad.bLeftTrigger = ToTriggerValue(RawTriggerAxisValue(axisValues, 3));
				state.Gamepad.bRightTrigger = ToTriggerValue(RawTriggerAxisValue(axisValues, 4));

				WORD& mapped = state.Gamepad.wButtons;
				bool labeledFaceButton = false;
				for (std::size_t index = 0; index < buttonCount; ++index)
				{
					const WORD mask = ButtonMaskFromLabel(controller.GetButtonLabel(static_cast<std::uint32_t>(index)));
					if (mask == XINPUT_A || mask == XINPUT_B || mask == XINPUT_X || mask == XINPUT_Y)
						labeledFaceButton = true;
					if (buttonValues[index]) mapped |= mask;
				}
				// Some drivers return Label::None. DualSense HID order is stable in that case.
				if (!labeledFaceButton)
				{
					SetRawButton(buttonValues.get(), buttonCount, 0, XINPUT_X, mapped);
					SetRawButton(buttonValues.get(), buttonCount, 1, XINPUT_A, mapped);
					SetRawButton(buttonValues.get(), buttonCount, 2, XINPUT_B, mapped);
					SetRawButton(buttonValues.get(), buttonCount, 3, XINPUT_Y, mapped);
					SetRawButton(buttonValues.get(), buttonCount, 4, XINPUT_LEFT_SHOULDER, mapped);
					SetRawButton(buttonValues.get(), buttonCount, 5, XINPUT_RIGHT_SHOULDER, mapped);
					SetRawButton(buttonValues.get(), buttonCount, 8, XINPUT_BACK, mapped);
					SetRawButton(buttonValues.get(), buttonCount, 9, XINPUT_START, mapped);
					SetRawButton(buttonValues.get(), buttonCount, 10, XINPUT_LEFT_THUMB, mapped);
					SetRawButton(buttonValues.get(), buttonCount, 11, XINPUT_RIGHT_THUMB, mapped);
				}
				if (!switchValues.empty()) SetDPadSwitch(switchValues.front(), mapped);

				deviceName = winrt::to_string(controller.DisplayName());
				if (deviceName.empty()) deviceName = "PS5 DualSense Wireless Controller";
				// Use the standard vibration API when this controller also has a Gamepad projection.
				g_ActiveWindowsGamepad = Gamepad::FromGameController(controller);
				return true;
			}
		}
		catch (...)
		{
			// Hot unplug or unavailable WinRT service: fall through to XInput safely.
		}
		return false;
	}

	bool HasGamepadButton(GamepadButtons buttons, GamepadButtons mask)
	{
		return (static_cast<std::uint32_t>(buttons) & static_cast<std::uint32_t>(mask)) != 0;
	}

	bool TryPollWindowsGamepad(XINPUT_STATE& state, std::string& deviceName)
	{
		if (!g_WindowsGamingInputReady) return false;
		try
		{
			const auto gamepads = Gamepad::Gamepads();
			if (gamepads.Size() == 0) return false;
			g_ActiveWindowsGamepad = gamepads.GetAt(0);
			const GamepadReading reading = g_ActiveWindowsGamepad.GetCurrentReading();
			state = {};
			state.Gamepad.sThumbLX = ToThumbValue(static_cast<float>(reading.LeftThumbstickX));
			state.Gamepad.sThumbLY = ToThumbValue(static_cast<float>(reading.LeftThumbstickY));
			state.Gamepad.sThumbRX = ToThumbValue(static_cast<float>(reading.RightThumbstickX));
			state.Gamepad.sThumbRY = ToThumbValue(static_cast<float>(reading.RightThumbstickY));
			state.Gamepad.bLeftTrigger = ToTriggerValue(static_cast<float>(reading.LeftTrigger));
			state.Gamepad.bRightTrigger = ToTriggerValue(static_cast<float>(reading.RightTrigger));

			WORD& mapped = state.Gamepad.wButtons;
			if (HasGamepadButton(reading.Buttons, GamepadButtons::A)) mapped |= XINPUT_A;
			if (HasGamepadButton(reading.Buttons, GamepadButtons::B)) mapped |= XINPUT_B;
			if (HasGamepadButton(reading.Buttons, GamepadButtons::X)) mapped |= XINPUT_X;
			if (HasGamepadButton(reading.Buttons, GamepadButtons::Y)) mapped |= XINPUT_Y;
			if (HasGamepadButton(reading.Buttons, GamepadButtons::LeftShoulder)) mapped |= XINPUT_LEFT_SHOULDER;
			if (HasGamepadButton(reading.Buttons, GamepadButtons::RightShoulder)) mapped |= XINPUT_RIGHT_SHOULDER;
			if (HasGamepadButton(reading.Buttons, GamepadButtons::View)) mapped |= XINPUT_BACK;
			if (HasGamepadButton(reading.Buttons, GamepadButtons::Menu)) mapped |= XINPUT_START;
			if (HasGamepadButton(reading.Buttons, GamepadButtons::LeftThumbstick)) mapped |= XINPUT_LEFT_THUMB;
			if (HasGamepadButton(reading.Buttons, GamepadButtons::RightThumbstick)) mapped |= XINPUT_RIGHT_THUMB;
			if (HasGamepadButton(reading.Buttons, GamepadButtons::DPadUp)) mapped |= XINPUT_UP;
			if (HasGamepadButton(reading.Buttons, GamepadButtons::DPadDown)) mapped |= XINPUT_DOWN;
			if (HasGamepadButton(reading.Buttons, GamepadButtons::DPadLeft)) mapped |= XINPUT_LEFT;
			if (HasGamepadButton(reading.Buttons, GamepadButtons::DPadRight)) mapped |= XINPUT_RIGHT;

			deviceName = "Windows Gaming Input Gamepad";
			const RawGameController raw = RawGameController::FromGameController(g_ActiveWindowsGamepad);
			if (raw)
			{
				const std::string displayName = winrt::to_string(raw.DisplayName());
				if (!displayName.empty()) deviceName = displayName;
			}
			return true;
		}
		catch (...)
		{
			g_ActiveWindowsGamepad = nullptr;
			return false;
		}
	}

	DirectX::XMFLOAT2 ApplyRadialDeadZone(float x, float y, float deadZone)
	{
		const float magnitude = std::sqrt(x * x + y * y);
		const float safeDeadZone = std::clamp(deadZone, 0.0f, 0.95f);
		if (magnitude <= safeDeadZone || magnitude <= 0.00001f)
		{
			return DirectX::XMFLOAT2(0.0f, 0.0f);
		}
		const float remapped = std::clamp((magnitude - safeDeadZone) / (1.0f - safeDeadZone), 0.0f, 1.0f);
		const float scale = remapped / magnitude;
		return DirectX::XMFLOAT2(x * scale, y * scale);
	}

	float StickMagnitude(const DirectX::XMFLOAT2& stick)
	{
		return std::clamp(std::sqrt(stick.x * stick.x + stick.y * stick.y), 0.0f, 1.0f);
	}

	bool StickWasOperated(const DirectX::XMFLOAT2& current, DirectX::XMFLOAT2& anchor)
	{
		// These thresholds select UI hints only; gameplay dead zones stay unchanged.
		constexpr float minimumMagnitude = 0.08f;
		constexpr float magnitudeStep = 0.045f;
		constexpr float fiveDegreesCos = 0.9961947f;
		const float magnitude = StickMagnitude(current);
		const float previousMagnitude = StickMagnitude(anchor);
		if (magnitude <= minimumMagnitude)
		{
			anchor = current;
			return false; // Returning to neutral is a release, not a new device choice.
		}
		const float alignment = previousMagnitude > minimumMagnitude
			? (current.x * anchor.x + current.y * anchor.y) / (magnitude * previousMagnitude)
			: 1.0f;
		const bool operated = previousMagnitude <= minimumMagnitude ||
			magnitude >= previousMagnitude + magnitudeStep || alignment < fiveDegreesCos;
		if (operated)
			anchor = current;
		else if (magnitude < previousMagnitude)
		{
			// Follow inward travel without counting the stick's release or losing the
			// heading anchor used to accumulate small, deliberate direction changes.
			anchor.x *= magnitude / previousMagnitude;
			anchor.y *= magnitude / previousMagnitude;
		}
		return operated;
	}

	bool TriggerWasOperated(BYTE current, BYTE& anchor)
	{
		const bool operated = current > XINPUT_GAMEPAD_TRIGGER_THRESHOLD &&
			(anchor <= XINPUT_GAMEPAD_TRIGGER_THRESHOLD || int(current) >= int(anchor) + 8);
		if (operated || current < anchor) anchor = current;
		return operated; // Releasing or holding a trigger never steals the UI back.
	}
}

Input* Input::m_Instance = {};
namespace { bool consumedUiNavigation[256]{}; }

void Input::RegisterRawGamepad(HWND window)
{
	const RAWINPUTDEVICE gamepad{ 0x01, 0x05, RIDEV_INPUTSINK | RIDEV_DEVNOTIFY, window };
	g_RawGamepadRegistered = RegisterRawInputDevices(&gamepad, 1, sizeof(gamepad)) != FALSE;
}

void Input::RecordRawGamepad(HRAWINPUT input)
{
	RAWINPUTHEADER header{};
	UINT headerSize = sizeof(header);
	if (GetRawInputData(input, RID_HEADER, &header, &headerSize, sizeof(header)) != sizeof(header) ||
		header.dwType != RIM_TYPEHID || !header.hDevice ||
		header.dwSize <= sizeof(header) + 2 * sizeof(DWORD) || header.dwSize > 65536) return;
	if (header.hDevice != g_DualSenseHidDevice)
	{
		if (g_DualSenseHidDevice) return;
		RID_DEVICE_INFO info{};
		UINT size = info.cbSize = sizeof(info);
		if (GetRawInputDeviceInfoW(header.hDevice, RIDI_DEVICEINFO, &info, &size) == UINT(-1) ||
			info.hid.dwVendorId != 0x054c ||
			(info.hid.dwProductId != 0x0ce6 && info.hid.dwProductId != 0x0df2)) return;
	}
	// The window and polling run on the same thread. Reuse the aligned storage for batches.
	static std::vector<std::max_align_t> storage;
	const auto words = (static_cast<std::size_t>(header.dwSize) + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t);
	if (storage.size() < words) storage.resize(words);
	UINT bytes = header.dwSize;
	if (GetRawInputData(input, RID_INPUT, storage.data(), &bytes, sizeof(header)) != header.dwSize) return;
	const auto* raw = reinterpret_cast<const RAWINPUT*>(storage.data());
	const auto& hid = raw->data.hid;
	const auto offset = static_cast<std::size_t>(hid.bRawData - reinterpret_cast<const BYTE*>(raw));
	if (offset > bytes || hid.dwSizeHid == 0 || hid.dwCount > (bytes - offset) / hid.dwSizeHid) return;
	for (DWORD index = 0; index < hid.dwCount; ++index)
	{
		if (DecodeDualSenseHid(hid.bRawData + static_cast<std::size_t>(index) * hid.dwSizeHid, hid.dwSizeHid, g_DualSenseHidState))
			g_DualSenseHidDevice = header.hDevice;
	}
}

void Input::RemoveRawGamepad(HANDLE device)
{
	if (device != g_DualSenseHidDevice) return;
	g_DualSenseHidDevice = nullptr;
	g_DualSenseHidState = {};
}

void Input::Create()
{
	if (m_Instance) return;
	m_Instance = new Input;
    for(bool& consumed:consumedUiNavigation)consumed=false;
	GetCursorPos(&m_Instance->mousePosition);
	m_Instance->mousePositionOld = m_Instance->mousePosition;
	try
	{
		winrt::init_apartment(winrt::apartment_type::multi_threaded);
		g_WindowsGamingInputReady = true;
		g_OwnsWinRtApartment = true;
	}
	catch (const winrt::hresult_error& error)
	{
		// If another system already initialized this thread in STA, WinRT is still usable.
		g_WindowsGamingInputReady = error.code() == RPC_E_CHANGED_MODE;
	}
}

namespace {
    bool transitionKeys[256]{};
    bool focusInputReset = false;
    WORD transitionButtons = 0;
    bool transitionLeftStick = false, transitionRightStick = false;
    bool transitionLeftTrigger = false, transitionRightTrigger = false;
}
void Input::BlockForSceneTransition()
{
    if (!m_Instance) return;
    for (int i=0; i<256; ++i) {
        transitionKeys[i] = transitionKeys[i] || (m_Instance->keyState[i] & 0x80) != 0;
        m_Instance->keyState[i] = m_Instance->keyState_old[i] = 0;
        m_Instance->pendingKeyPress[i] = m_Instance->pendingKeyRelease[i] = false;
        m_Instance->frameKeyPress[i] = m_Instance->frameKeyRelease[i] = false;
    }
    auto& pad = m_Instance->controllerState.Gamepad;
    transitionButtons |= pad.wButtons;
    transitionLeftStick |= std::abs(pad.sThumbLX)>8000 || std::abs(pad.sThumbLY)>8000;
    transitionRightStick |= std::abs(pad.sThumbRX)>8000 || std::abs(pad.sThumbRY)>8000;
    transitionLeftTrigger |= pad.bLeftTrigger>30;
    transitionRightTrigger |= pad.bRightTrigger>30;
    m_Instance->controllerState = m_Instance->controllerState_old = {};
    m_Instance->mouseWheelAccumulated = m_Instance->mouseWheelDelta = 0;
    m_Instance->mouseMove = {0,0};
    m_Instance->deviceMouseMotion = {0,0};
}

void Input::ResetAfterFocusChange()
{
    focusInputReset = true;
    BlockForSceneTransition();
    if(m_Instance)for(int key=0;key<256;++key)
        m_Instance->messageKeyKnown[key]=m_Instance->messageKeyDown[key]=false;
}

void Input::ResolveRecordedKeyState()
{
    // Once a message establishes this key's state, use that same stream for
    // held state as well. Mixing an event edge with a delayed polling edge can
    // otherwise toggle H/F1 twice for one physical press.
    for(int key=0;key<256;++key)if(messageKeyKnown[key])
        keyState[key]=(keyState[key]&0x7f)|(messageKeyDown[key]?0x80:0);
}

bool Input::QuarantineFocusInput(bool active)
{
    if(!active){BlockForSceneTransition();return false;}
    BYTE keyboard[256];bool presses[256],releases[256];
    for(int key=0;key<256;++key)
    {keyboard[key]=keyState[key];presses[key]=frameKeyPress[key];releases[key]=frameKeyRelease[key];}
    BlockForSceneTransition();
    bool fresh=false;
    for(int key=0;key<256;++key)if(presses[key])
    {
        transitionKeys[key]=false;keyState[key]=keyboard[key];keyState_old[key]=0;
        frameKeyPress[key]=true;frameKeyRelease[key]=releases[key];fresh=true;
    }
    return fresh;
}

void Input::ResetMousePosition()
{
    if (!m_Instance) return;
    GetCursorPos(&m_Instance->mousePosition);
    m_Instance->mousePositionOld = m_Instance->mousePosition;
    m_Instance->mouseMove = {0, 0};
}

void Input::SuppressGameMouse()
{
    if (!m_Instance) return;
    for (int key : {VK_LBUTTON,VK_RBUTTON,VK_MBUTTON,VK_XBUTTON1,VK_XBUTTON2}) {
        transitionKeys[key] |= (m_Instance->keyState[key] & 0x80) != 0;
        m_Instance->keyState[key] = m_Instance->keyState_old[key] = 0;
        m_Instance->pendingKeyPress[key] = m_Instance->pendingKeyRelease[key] = false;
        m_Instance->frameKeyPress[key] = m_Instance->frameKeyRelease[key] = false;
    }
    m_Instance->mouseWheelAccumulated = m_Instance->mouseWheelDelta = 0;
    m_Instance->mouseMove = {0,0};
}

void Input::Update()
{
	if (!m_Instance) return;
	const bool wasControllerConnected = m_Instance->controllerConnected;
	for (int i = 0; i < 256; ++i) m_Instance->keyState_old[i] = m_Instance->keyState[i];
	m_Instance->controllerState_old = m_Instance->controllerState;
	m_Instance->mousePositionOld = m_Instance->mousePosition;
	m_Instance->mouseWheelDelta = m_Instance->mouseWheelAccumulated;
	m_Instance->mouseWheelAccumulated = 0;

	GetKeyboardState(m_Instance->keyState);
    m_Instance->ResolveRecordedKeyState();
    for (int key=0; key<256; ++key)
    {
        m_Instance->frameKeyPress[key] = m_Instance->pendingKeyPress[key];
        m_Instance->frameKeyRelease[key] = m_Instance->pendingKeyRelease[key];
        m_Instance->pendingKeyPress[key] = m_Instance->pendingKeyRelease[key] = false;
    }
	GetCursorPos(&m_Instance->mousePosition);
	m_Instance->mouseMove.x = static_cast<float>(m_Instance->mousePosition.x - m_Instance->mousePositionOld.x);
	m_Instance->mouseMove.y = static_cast<float>(m_Instance->mousePosition.y - m_Instance->mousePositionOld.y);

	XINPUT_STATE state{};
	std::string deviceName;
	ControllerBackend backend = ControllerBackend::None;
	bool connected = TryPollDualSenseRaw(state, deviceName);
	if (connected)
	{
		backend = ControllerBackend::DualSenseRaw;
	}
	else if (TryPollWindowsGamepad(state, deviceName))
	{
		connected = true;
		backend = ControllerBackend::WindowsGamingInput;
	}
	else if (XInputGetState(0, &state) == ERROR_SUCCESS)
	{
		connected = true;
		backend = ControllerBackend::XInput;
		deviceName = "XInput Game Controller";
		g_ActiveWindowsGamepad = nullptr;
	}
	else if (g_DualSenseHidDevice)
	{
		state = g_DualSenseHidState;
		connected = true;
		backend = ControllerBackend::DualSenseHid;
		deviceName = "DualSense (Win32 Raw Input)";
		g_ActiveWindowsGamepad = nullptr;
	}
	else
	{
		state = {};
		deviceName = "Not Connected";
		g_ActiveWindowsGamepad = nullptr;
	}

    bool acceptFocusInput = Application::IsGameWindowActive();
#if defined(_DEBUG)
    if (MotionPauseReviewInput::Active)
    {
        state = MotionPauseReviewInput::Controller;
        backend = ControllerBackend::None;
        connected = true;
        acceptFocusInput = true;
    }
#endif
	m_Instance->controllerState = state;
	m_Instance->physicalAttackHeld = (m_Instance->keyState[VK_RBUTTON] & 0x80) != 0 ||
        (connected && RightTriggerDown(state));
	// On the first connected frame, synchronize edge state so held buttons cannot fire once.
	if (connected && !wasControllerConnected)
	{
		m_Instance->controllerState_old = state;
	}
	m_Instance->controllerConnected = connected;
	m_Instance->controllerBackend = backend;
	m_Instance->controllerDeviceName = deviceName;
	if (m_Instance->VibrationTime > 0)
	{
		--m_Instance->VibrationTime;
		if (m_Instance->VibrationTime == 0) SetVibration(0, 0.0f);
	}
    // Each held control must be released/neutral once; other controls work immediately.
    for (int i=0; i<256; ++i) {
        if(m_Instance->frameKeyRelease[i])transitionKeys[i]=false;
        transitionKeys[i] = transitionKeys[i] && (m_Instance->keyState[i] & 0x80) != 0;
        if (transitionKeys[i]) m_Instance->keyState[i] = m_Instance->keyState_old[i] = 0;
        if (transitionKeys[i]) m_Instance->frameKeyPress[i] = m_Instance->frameKeyRelease[i] = false;
    }
    auto& pad = m_Instance->controllerState.Gamepad;
    transitionButtons &= pad.wButtons;
    pad.wButtons &= ~transitionButtons;
    m_Instance->controllerState_old.Gamepad.wButtons &= ~transitionButtons;
    transitionLeftStick &= std::abs(pad.sThumbLX)>8000 || std::abs(pad.sThumbLY)>8000;
    transitionRightStick &= std::abs(pad.sThumbRX)>8000 || std::abs(pad.sThumbRY)>8000;
    transitionLeftTrigger &= pad.bLeftTrigger>30;
    transitionRightTrigger &= pad.bRightTrigger>30;
    if (transitionLeftStick) pad.sThumbLX = pad.sThumbLY = 0;
    if (transitionRightStick) pad.sThumbRX = pad.sThumbRY = 0;
    if (transitionLeftTrigger) pad.bLeftTrigger = 0;
    if (transitionRightTrigger) pad.bRightTrigger = 0;
    const bool canSelectDevice = !focusInputReset && acceptFocusInput;
    bool freshKeyAfterFocus=false;
    if (!canSelectDevice) {
        // Held controls remain quarantined; genuinely new post-focus message
        // events survive. Auto-repeat is never recorded as a fresh press.
        freshKeyAfterFocus=m_Instance->QuarantineFocusInput(acceptFocusInput);
        focusInputReset = false;
    }
	m_Instance->UpdateLastInputDevice(canSelectDevice || freshKeyAfterFocus, connected && !wasControllerConnected);

}

void Input::UpdateLastInputDevice(bool allowSelection, bool controllerJustConnected)
{
	const DirectX::XMFLOAT2 left = GetLeftAnalogStick();
	const DirectX::XMFLOAT2 right = GetRightAnalogStick();
	const auto& pad = controllerState.Gamepad;
	if (!allowSelection || controllerJustConnected || !controllerConnected)
	{
		// Focus/connection changes establish a baseline, not user activity.
		deviceLeftStickAnchor = left;
		deviceRightStickAnchor = right;
		deviceLeftTriggerAnchor = pad.bLeftTrigger;
		deviceRightTriggerAnchor = pad.bRightTrigger;
		if (!allowSelection)
		{
			deviceMouseMotion = {};
			return;
		}
	}

	bool keyboardMouseOperated = mouseWheelDelta != 0;
	for (int key = 0; key < 256 && !keyboardMouseOperated; ++key)
		keyboardMouseOperated = GetKeyTrigger(key);
	// Accumulate real motion so slow mouse use works; a cancelling 1px jitter
	// does not override the gamepad. ResetMousePosition already removes OS warps.
	deviceMouseMotion.x += mouseMove.x;
	deviceMouseMotion.y += mouseMove.y;
	keyboardMouseOperated |= deviceMouseMotion.x * deviceMouseMotion.x +
		deviceMouseMotion.y * deviceMouseMotion.y >= 4.0f;
	if (keyboardMouseOperated) deviceMouseMotion = {};

	bool controllerOperated = false;
	if (controllerConnected && !controllerJustConnected)
	{
		const bool newButton = (pad.wButtons & ~controllerState_old.Gamepad.wButtons) != 0;
		const bool leftOperated = StickWasOperated(left, deviceLeftStickAnchor);
		const bool rightOperated = StickWasOperated(right, deviceRightStickAnchor);
		const bool leftTriggerOperated = TriggerWasOperated(pad.bLeftTrigger, deviceLeftTriggerAnchor);
		const bool rightTriggerOperated = TriggerWasOperated(pad.bRightTrigger, deviceRightTriggerAnchor);
		controllerOperated = newButton || leftOperated || rightOperated ||
			leftTriggerOperated || rightTriggerOperated;
	}
	// Simultaneous fresh input is deterministic: explicit keyboard/mouse activity
	// wins, so moving the ImGui mouse is usable while a pad control is held.
	if (keyboardMouseOperated) lastInputDevice = LastInputDevice::KeyboardMouse;
	else if (controllerOperated) lastInputDevice = LastInputDevice::GamePad;
	// No event (including a release) deliberately leaves the last device intact.
}

void Input::Release()
{
	SetVibration(0, 0.0f);
	if (g_RawGamepadRegistered)
	{
		const RAWINPUTDEVICE gamepad{ 0x01, 0x05, RIDEV_REMOVE, nullptr };
		RegisterRawInputDevices(&gamepad, 1, sizeof(gamepad));
		g_RawGamepadRegistered = false;
	}
	RemoveRawGamepad(g_DualSenseHidDevice);
	delete m_Instance;
	m_Instance = nullptr;
	g_ActiveWindowsGamepad = nullptr;
	if (g_OwnsWinRtApartment)
	{
		winrt::uninit_apartment();
	}
	g_OwnsWinRtApartment = false;
	g_WindowsGamingInputReady = false;
}

void Input::RecordKeyEvent(int key, bool down, bool repeated)
{
    if (!m_Instance || key<0 || key>=256) return;
    m_Instance->messageKeyKnown[key]=true;
    m_Instance->messageKeyDown[key]=down;
    if (down && !repeated){consumedUiNavigation[key]=false;m_Instance->pendingKeyPress[key]=true;}
    if (!down) m_Instance->pendingKeyRelease[key]=true;
}

void Input::DiscardActionEdges()
{
    if (!m_Instance) return;
    for(int key=0;key<256;++key)
    {
        m_Instance->keyState_old[key]=m_Instance->keyState[key];
        m_Instance->frameKeyPress[key]=m_Instance->frameKeyRelease[key]=false;
        m_Instance->pendingKeyPress[key]=m_Instance->pendingKeyRelease[key]=false;
    }
    m_Instance->controllerState_old=m_Instance->controllerState;
    m_Instance->mouseWheelAccumulated=m_Instance->mouseWheelDelta=0;
    m_Instance->mouseMove={};
}

void Input::ConsumeControlsHelpInput()
{
    if(!m_Instance)return;
    // A consumed short tap must not reappear as a delayed polling/focus edge.
    // Re-arm on a genuinely new non-repeat WM_KEYDOWN, not a fixed time delay.
    consumedUiNavigation[VK_H]=consumedUiNavigation[VK_ESCAPE]=true;
    transitionButtons |= m_Instance->controllerState.Gamepad.wButtons & XINPUT_START;
    DiscardActionEdges();
}
bool Input::GetKeyPress(int key) { return m_Instance && key>=0 && key<256 && ((m_Instance->keyState[key] & 0x80) || m_Instance->frameKeyPress[key]); }
bool Input::GetKeyTrigger(int key) { return m_Instance && key>=0 && key<256 && !consumedUiNavigation[key] && (m_Instance->frameKeyPress[key] || ((m_Instance->keyState[key] & 0x80) && !(m_Instance->keyState_old[key] & 0x80))); }
bool Input::GetKeyRelease(int key) { return m_Instance && key>=0 && key<256 && (m_Instance->frameKeyRelease[key] || (!(m_Instance->keyState[key] & 0x80) && (m_Instance->keyState_old[key] & 0x80))); }

DirectX::XMFLOAT2 Input::GetMouseMove() { return m_Instance ? m_Instance->mouseMove : DirectX::XMFLOAT2(0.0f, 0.0f); }
bool Input::GetMouseLeftPress() { return GetKeyPress(VK_LBUTTON); }
bool Input::GetMouseLeftTrigger() { return GetKeyTrigger(VK_LBUTTON); }
bool Input::GetMouseLeftRelease() { return GetKeyRelease(VK_LBUTTON); }
bool Input::GetMouseRightPress() { return GetKeyPress(VK_RBUTTON); }
bool Input::GetMouseRightTrigger() { return GetKeyTrigger(VK_RBUTTON); }
bool Input::GetMouseRightRelease() { return GetKeyRelease(VK_RBUTTON); }
int Input::GetMouseWheelDelta() { return m_Instance ? m_Instance->mouseWheelDelta : 0; }
bool Input::GetMouseWheelUpTrigger() { return GetMouseWheelDelta() > 0; }
bool Input::GetMouseWheelDownTrigger() { return GetMouseWheelDelta() < 0; }
void Input::AddMouseWheelDelta(int delta) { if (m_Instance) m_Instance->mouseWheelAccumulated += delta; }

DirectX::XMFLOAT2 Input::GetLeftAnalogStick()
{
	const DirectX::XMFLOAT2 raw = GetRawLeftAnalogStick();
	return ApplyRadialDeadZone(raw.x, raw.y, GameTuning::Controller().LeftStickDeadZone);
}

DirectX::XMFLOAT2 Input::GetRightAnalogStick()
{
	DirectX::XMFLOAT2 raw = GetRawRightAnalogStick();
	float y = raw.y;
	if (GameTuning::Controller().InvertCameraY >= 0.5f) y = -y;
	return ApplyRadialDeadZone(raw.x, y, GameTuning::Controller().RightStickDeadZone);
}

DirectX::XMFLOAT2 Input::GetRawLeftAnalogStick()
{
	if (!m_Instance || !m_Instance->controllerConnected) return DirectX::XMFLOAT2(0.0f, 0.0f);
	return DirectX::XMFLOAT2(
		std::clamp(m_Instance->controllerState.Gamepad.sThumbLX / 32767.0f, -1.0f, 1.0f),
		std::clamp(m_Instance->controllerState.Gamepad.sThumbLY / 32767.0f, -1.0f, 1.0f));
}

DirectX::XMFLOAT2 Input::GetRawRightAnalogStick()
{
	if (!m_Instance || !m_Instance->controllerConnected) return DirectX::XMFLOAT2(0.0f, 0.0f);
	return DirectX::XMFLOAT2(
		std::clamp(m_Instance->controllerState.Gamepad.sThumbRX / 32767.0f, -1.0f, 1.0f),
		std::clamp(m_Instance->controllerState.Gamepad.sThumbRY / 32767.0f, -1.0f, 1.0f));
}

float Input::GetLeftStickMagnitude() { return StickMagnitude(GetLeftAnalogStick()); }
float Input::GetRightStickMagnitude() { return StickMagnitude(GetRightAnalogStick()); }

DirectX::XMFLOAT2 Input::GetMoveInput()
{
	DirectX::XMFLOAT2 result = DebugTuningOverlay::WantsGamepadCapture()
		? DirectX::XMFLOAT2(0.0f, 0.0f) : GetLeftAnalogStick();
	if (GetKeyPress(VK_W)) result.y += 1.0f;
	if (GetKeyPress(VK_S)) result.y -= 1.0f;
	if (GetKeyPress(VK_D)) result.x += 1.0f;
	if (GetKeyPress(VK_A)) result.x -= 1.0f;
	const float magnitude = std::sqrt(result.x * result.x + result.y * result.y);
	if (magnitude > 1.0f)
	{
		result.x /= magnitude;
		result.y /= magnitude;
	}
	return result;
}

DirectX::XMFLOAT2 Input::GetCameraInput() { return DebugTuningOverlay::WantsGamepadCapture() ? DirectX::XMFLOAT2(0.0f, 0.0f) : GetRightAnalogStick(); }
bool Input::IsAttackPressed()
{
	if (!m_Instance) return false;
	const bool padEnabled = !DebugTuningOverlay::WantsGamepadCapture() && m_Instance->controllerConnected;
	const bool padWasHeld = padEnabled && RightTriggerDown(m_Instance->controllerState_old);
	const bool mouseWasHeld = (m_Instance->keyState_old[VK_RBUTTON] & 0x80) != 0;
	return (!DebugTuningOverlay::WantsMouseCapture() && GetMouseRightTrigger() && !padWasHeld) ||
		(padEnabled && RightTriggerDown(m_Instance->controllerState) && !padWasHeld && !mouseWasHeld);
}
bool Input::IsAttackHeld()
{
	return (!DebugTuningOverlay::WantsMouseCapture() && GetMouseRightPress()) || (!DebugTuningOverlay::WantsGamepadCapture() && m_Instance &&
		m_Instance->controllerConnected && RightTriggerDown(m_Instance->controllerState));
}
bool Input::IsAttackPhysicallyHeld() { return m_Instance && m_Instance->physicalAttackHeld; }
bool Input::IsAttackReleased()
{
	if (!m_Instance) return false;
	const bool padEnabled = !DebugTuningOverlay::WantsGamepadCapture();
	const bool padHeld = padEnabled && m_Instance->controllerConnected && RightTriggerDown(m_Instance->controllerState);
	return !padHeld && (GetMouseRightRelease() ||
		(padEnabled && RightTriggerDown(m_Instance->controllerState_old) && !GetMouseRightPress()));
}
bool Input::IsDodgePressed()
{
	return (!DebugTuningOverlay::WantsKeyboardCapture() && GetKeyTrigger(VK_SPACE)) ||
        (!DebugTuningOverlay::WantsMouseCapture() && (GetMouseWheelUpTrigger() || GetMouseWheelDownTrigger())) ||
        (!DebugTuningOverlay::WantsGamepadCapture() && GetButtonTrigger(XINPUT_B));
}
bool Input::IsGuardHeld()
{
	return
		(!DebugTuningOverlay::WantsKeyboardCapture()
			&& GetKeyPress(VK_F))
		|| (!DebugTuningOverlay::WantsMouseCapture()
			&& GetKeyPress(VK_LBUTTON))
		|| (!DebugTuningOverlay::WantsGamepadCapture()
			&& GetLeftTrigger() > 0.2f);
}

bool Input::IsGuardPressed()
{
	if (!m_Instance) return false;

	const bool padEnabled =
		!DebugTuningOverlay::WantsGamepadCapture()
		&& m_Instance->controllerConnected;

	const bool padWasHeld = padEnabled &&
		m_Instance->controllerState_old.Gamepad.bLeftTrigger
		/ 255.0f > 0.2f;

	const bool keyWasHeld =
		(m_Instance->keyState_old[VK_F] & 0x80) != 0;

	const bool mouseWasHeld =
		(m_Instance->keyState_old[VK_LBUTTON] & 0x80) != 0;

	const bool wasHeld =
		padWasHeld || keyWasHeld || mouseWasHeld;

	return IsGuardHeld() && !wasHeld;
}
// Compatibility for archived tools; jumping is no longer a gameplay action.
bool Input::IsJumpPressed() { return false; }
bool Input::IsLockOnPressed() { return (!DebugTuningOverlay::WantsKeyboardCapture() && GetKeyTrigger(VK_E)) || (!DebugTuningOverlay::WantsGamepadCapture() && GetButtonTrigger(XINPUT_RIGHT_THUMB)); }
bool Input::IsConfirmPressed() { return GetKeyTrigger(VK_RETURN) || GetButtonTrigger(XINPUT_A); }
bool Input::IsCancelPressed() { return GetKeyTrigger(VK_ESCAPE) || GetButtonTrigger(XINPUT_B); }
bool Input::IsPausePressed() { return !GameTuning::IsOverlayVisible() && (GetKeyTrigger(VK_ESCAPE) || GetButtonTrigger(XINPUT_START)); }
bool Input::IsControlsHelpPressed() { return GetKeyTrigger(VK_H); }
bool Input::IsDebugOverlayTogglePressed()
{
#if defined(_DEBUG)
	return GetKeyTrigger(VK_F1) || GetButtonTrigger(XINPUT_BACK);
#else
	return false;
#endif
}

float Input::GetLeftTrigger() { return m_Instance && m_Instance->controllerConnected ? m_Instance->controllerState.Gamepad.bLeftTrigger / 255.0f : 0.0f; }
float Input::GetRightTrigger() { return m_Instance && m_Instance->controllerConnected ? m_Instance->controllerState.Gamepad.bRightTrigger / 255.0f : 0.0f; }
bool Input::GetButtonPress(WORD btn) { return m_Instance && m_Instance->controllerConnected && (m_Instance->controllerState.Gamepad.wButtons & btn) != 0; }
bool Input::GetButtonTrigger(WORD btn) { return m_Instance && m_Instance->controllerConnected && (m_Instance->controllerState.Gamepad.wButtons & btn) != 0 && (m_Instance->controllerState_old.Gamepad.wButtons & btn) == 0; }
bool Input::GetButtonRelease(WORD btn) { return m_Instance && (m_Instance->controllerState.Gamepad.wButtons & btn) == 0 && (m_Instance->controllerState_old.Gamepad.wButtons & btn) != 0; }

bool Input::IsControllerConnected() { return m_Instance && m_Instance->controllerConnected; }
ControllerBackend Input::GetControllerBackend() { return m_Instance ? m_Instance->controllerBackend : ControllerBackend::None; }
const char* Input::GetControllerBackendName()
{
	switch (GetControllerBackend())
	{
	case ControllerBackend::DualSenseRaw: return "Windows.Gaming.Input RawGameController (DualSense)";
	case ControllerBackend::DualSenseHid: return "Win32 Raw Input (DualSense)";
	case ControllerBackend::WindowsGamingInput: return "Windows.Gaming.Input Gamepad";
	case ControllerBackend::XInput: return "XInput";
	case ControllerBackend::None:
	default: return "None";
	}
}
const char* Input::GetControllerDeviceName() { return m_Instance ? m_Instance->controllerDeviceName.c_str() : "Not Connected"; }
LastInputDevice Input::GetLastInputDevice() { return m_Instance ? m_Instance->lastInputDevice : LastInputDevice::KeyboardMouse; }
const char* Input::GetLastInputDeviceName() { return GetLastInputDevice() == LastInputDevice::GamePad ? "GamePad" : "Keyboard / Mouse"; }

void Input::SetVibration(int frame, float power)
{
	if (!m_Instance) return;
	const float clampedPower = std::clamp(power, 0.0f, 1.0f);
	if ((m_Instance->controllerBackend == ControllerBackend::WindowsGamingInput ||
		m_Instance->controllerBackend == ControllerBackend::DualSenseRaw) && g_ActiveWindowsGamepad)
	{
		try
		{
			GamepadVibration vibration{};
			vibration.LeftMotor = clampedPower;
			vibration.RightMotor = clampedPower;
			g_ActiveWindowsGamepad.Vibration(vibration);
		}
		catch (...) {}
	}
	else if (m_Instance->controllerBackend == ControllerBackend::XInput)
	{
		XINPUT_VIBRATION vibration{};
		vibration.wLeftMotorSpeed = static_cast<WORD>(clampedPower * 65535.0f);
		vibration.wRightMotorSpeed = static_cast<WORD>(clampedPower * 65535.0f);
		XInputSetState(0, &vibration);
	}
	m_Instance->VibrationTime = (std::max)(frame, 0);
}

#if defined(_DEBUG)
void Input::SetValidationButtons(bool attack, bool lockOn)
{
    static bool oldAttack=false, oldLock=false;
    if(!m_Instance) return;
    m_Instance->keyState_old[VK_RBUTTON]=oldAttack ? 0x80 : 0;
    m_Instance->keyState[VK_RBUTTON]=attack ? 0x80 : 0;
    m_Instance->keyState_old[VK_E]=oldLock ? 0x80 : 0;
    m_Instance->keyState[VK_E]=lockOn ? 0x80 : 0;
    oldAttack=attack; oldLock=lockOn;
}
#endif

void Input::SetPerformanceValidationInput(bool forward, bool backward, bool run, bool attack, bool dodge, bool lockOn)
{
    if (!m_Instance) return;
    m_Instance->keyState[VK_W] = forward ? 0x80 : 0;
    m_Instance->keyState[VK_S] = backward ? 0x80 : 0;
    m_Instance->keyState[VK_SHIFT] = run ? 0x80 : 0;
    m_Instance->keyState[VK_RBUTTON] = attack ? 0x80 : 0;
    m_Instance->keyState[VK_E] = lockOn ? 0x80 : 0;
    if (dodge) m_Instance->mouseWheelDelta = WHEEL_DELTA;
}

void Input::SetMotionValidationLateral(bool left, bool right)
{
	// Called only by the marker-gated Hunter motion integration exercise.
	if (!m_Instance) return;
	m_Instance->keyState[VK_A]=left ? 0x80 : 0;
	m_Instance->keyState[VK_D]=right ? 0x80 : 0;
}

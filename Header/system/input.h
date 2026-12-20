#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <Xinput.h>
#include <string>

#pragma comment (lib, "xinput.lib")

#define XINPUT_A              0x1000
#define XINPUT_B              0x2000
#define XINPUT_X              0x4000
#define XINPUT_Y              0x8000
#define XINPUT_UP             0x0001
#define XINPUT_DOWN           0x0002
#define XINPUT_LEFT           0x0004
#define XINPUT_RIGHT          0x0008
#define XINPUT_START          0x0010
#define XINPUT_BACK           0x0020
#define XINPUT_LEFT_THUMB     0x0040
#define XINPUT_RIGHT_THUMB    0x0080
#define XINPUT_LEFT_SHOULDER  0x0100
#define XINPUT_RIGHT_SHOULDER 0x0200

#define VK_0 0x30
#define VK_1 0x31
#define VK_2 0x32
#define VK_3 0x33
#define VK_4 0x34
#define VK_5 0x35
#define VK_6 0x36
#define VK_7 0x37
#define VK_8 0x38
#define VK_9 0x39
#define VK_A 0x41
#define VK_B 0x42
#define VK_C 0x43
#define VK_D 0x44
#define VK_E 0x45
#define VK_F 0x46
#define VK_G 0x47
#define VK_H 0x48
#define VK_I 0x49
#define VK_J 0x4A
#define VK_K 0x4B
#define VK_L 0x4C
#define VK_M 0x4D
#define VK_N 0x4E
#define VK_O 0x4F
#define VK_P 0x50
#define VK_Q 0x51
#define VK_R 0x52
#define VK_S 0x53
#define VK_T 0x54
#define VK_U 0x55
#define VK_V 0x56
#define VK_W 0x57
#define VK_X 0x58
#define VK_Y 0x59
#define VK_Z 0x5A

enum class LastInputDevice
{
	KeyboardMouse,
	GamePad
};

enum class ControllerBackend
{
	None,
	XInput,
	WindowsGamingInput,
	DualSenseRaw,
	DualSenseHid
};

class Input
{
private:
#if defined(_DEBUG)
	friend struct ControllerR2Checks;
    friend struct ParryRegressionReview;
	friend struct StickyInputDeviceChecks;
	friend struct StickyUIStaminaReview;
	friend struct FeedbackSprintReview;
#endif
#if defined(CODEX_RELEASE_COMBAT_QA) && !defined(_DEBUG)
    friend struct FeedbackSprintReview;
#endif
	static Input* m_Instance;

	BYTE keyState[256]{};
	BYTE keyState_old[256]{};
	bool pendingKeyPress[256]{}, pendingKeyRelease[256]{};
	bool frameKeyPress[256]{}, frameKeyRelease[256]{};
    bool messageKeyKnown[256]{}, messageKeyDown[256]{};
	bool physicalAttackHeld = false;

	XINPUT_STATE controllerState{};
	XINPUT_STATE controllerState_old{};
	bool controllerConnected = false;
	ControllerBackend controllerBackend = ControllerBackend::None;
	std::string controllerDeviceName = "Not Connected";
	LastInputDevice lastInputDevice = LastInputDevice::KeyboardMouse;
	DirectX::XMFLOAT2 deviceLeftStickAnchor{};
	DirectX::XMFLOAT2 deviceRightStickAnchor{};
	DirectX::XMFLOAT2 deviceMouseMotion{};
	BYTE deviceLeftTriggerAnchor = 0;
	BYTE deviceRightTriggerAnchor = 0;
	// UI device selection is event-based, separate from held gameplay controls.
	void UpdateLastInputDevice(bool allowSelection, bool controllerJustConnected);
    bool QuarantineFocusInput(bool active);
    void ResolveRecordedKeyState();

	POINT mousePosition{};
	POINT mousePositionOld{};
	DirectX::XMFLOAT2 mouseMove{};
	int mouseWheelAccumulated = 0;
	int mouseWheelDelta = 0;

	int VibrationTime = 0;

public:
	#if defined(_DEBUG)
    static void SetValidationButtons(bool attack, bool lockOn);
#endif
	// 明示的な性能検証起動だけで、実入力と同じキー状態を再現する。
	static void SetPerformanceValidationInput(bool forward, bool backward, bool run, bool attack, bool dodge, bool lockOn);
	static void SetMotionValidationLateral(bool left, bool right);
	static void Create();
	static void RegisterRawGamepad(HWND window);
	static void RecordRawGamepad(HRAWINPUT input);
	static void RemoveRawGamepad(HANDLE device);
	static void Update();
	static void Release();
	static void BlockForSceneTransition();
	static void SuppressGameMouse();
	static void ResetAfterFocusChange();
	// Rebases OS cursor warps without generating a camera movement next frame.
	static void ResetMousePosition();
	// Message edges survive a press/release pair between two polling frames.
	static void RecordKeyEvent(int key, bool down, bool repeated = false);
	static void DiscardActionEdges();
    static void ConsumeControlsHelpInput();

	static bool GetKeyPress(int key);
	static bool GetKeyTrigger(int key);
	static bool GetKeyRelease(int key);

	static DirectX::XMFLOAT2 GetMouseMove();
	static bool GetMouseLeftPress();
	static bool GetMouseLeftTrigger();
	static bool GetMouseLeftRelease();
	static bool GetMouseRightPress();
	static bool GetMouseRightTrigger();
	static bool GetMouseRightRelease();
	static int GetMouseWheelDelta();
	static bool GetMouseWheelUpTrigger();
	static bool GetMouseWheelDownTrigger();
	static void AddMouseWheelDelta(int delta);

	static DirectX::XMFLOAT2 GetLeftAnalogStick();
	static DirectX::XMFLOAT2 GetRightAnalogStick();
	static DirectX::XMFLOAT2 GetRawLeftAnalogStick();
	static DirectX::XMFLOAT2 GetRawRightAnalogStick();
	static float GetLeftStickMagnitude();
	static float GetRightStickMagnitude();

	// Keyboard/MouseとControllerを同じゲームActionへまとめた取得口。
	static DirectX::XMFLOAT2 GetMoveInput();
	static DirectX::XMFLOAT2 GetCameraInput();
	static bool IsAttackPressed();
	static bool IsAttackHeld();
    static bool IsGuardHeld();
    static bool IsGuardPressed();
	static bool IsAttackPhysicallyHeld();
	static bool IsAttackReleased();
	static bool IsDodgePressed();
	static bool IsJumpPressed();
	static bool IsLockOnPressed();
	static bool IsConfirmPressed();
	static bool IsCancelPressed();
	static bool IsPausePressed();
	static bool IsControlsHelpPressed();
	static bool IsDebugOverlayTogglePressed();

	static float GetLeftTrigger();
	static float GetRightTrigger();

	static bool GetButtonPress(WORD btn);
	static bool GetButtonTrigger(WORD btn);
	static bool GetButtonRelease(WORD btn);

	static bool IsControllerConnected();
	static ControllerBackend GetControllerBackend();
	static const char* GetControllerBackendName();
	static const char* GetControllerDeviceName();
	static LastInputDevice GetLastInputDevice();
	static const char* GetLastInputDeviceName();

	static void SetVibration(int frame = 1, float power = 1.0f);
};

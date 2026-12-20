#pragma once

#include <xaudio2.h>
#include <array>
#include <memory>
#include <vector>

// サウンドファイル
typedef enum
{
	SOUND_LABEL_BGM_TITLE = 0,
	SOUND_LABEL_BGM_EXPLORATION,
	SOUND_LABEL_FOOTSTEP_STONE_01,
	SOUND_LABEL_FOOTSTEP_STONE_02,
	SOUND_LABEL_FOOTSTEP_STONE_03,
	SOUND_LABEL_FOOTSTEP_STONE_04,
	SOUND_LABEL_ATTACK_SWING,
	SOUND_LABEL_DODGE_MOVE,

	SOUND_LABEL_ATTACK_HIT_LIGHT,
    SOUND_LABEL_ATTACK_HIT_HEAVY,
    SOUND_LABEL_CHARGE_ATTACK_HIT,
	SOUND_LABEL_ENEMY_DEATH_FALL,
	SOUND_LABEL_GUARD_BLOCK,
	SOUND_LABEL_JUST_GUARD,
	SOUND_LABEL_PARRY_RIPOSTE,
	SOUND_LABEL_WEAPON_WALL,
	SOUND_LABEL_MENU_OPEN,
	SOUND_LABEL_MENU_MOVE,
	SOUND_LABEL_MENU_CONFIRM,
	SOUND_LABEL_MENU_BACK,
	SOUND_LABEL_ENEMY_HEARD_FOOTSTEPS,
	SOUND_LABEL_ENEMY_SPOTTED_PLAYER,
	SOUND_LABEL_MAX,
} SOUND_LABEL;

class Sound {
private:
	// パラメータ構造体
	typedef struct
	{
		LPCSTR filename;	// 音声ファイルまでのパスを設定
		bool bLoop;			// trueでループ。通常BGMはture、SEはfalse。
		float volume;
	} PARAM;

	PARAM m_param[SOUND_LABEL_MAX] =
	{
		{"assets/audio/OriginalBGM/BGM_Title.wav", true, 1.00f},
		{"assets/audio/OriginalBGM/BGM_Exploration_32k16.wav", true, 1.00f},
		{"assets/audio/Footsteps/footstep_stone_01.wav", false, 1.00f},
		{"assets/audio/Footsteps/footstep_stone_02.wav", false, 1.00f},
		{"assets/audio/Footsteps/footstep_stone_03.wav", false, 1.00f},
		{"assets/audio/Footsteps/footstep_stone_04.wav", false, 1.00f},
		{nullptr, false, 1.00f},
		{"assets/audio/Movement/Move.wav", false, 1.00f},
		{"assets/audio/Combat/HitImpactSword.wav", false, 1.0f},
		{"assets/audio/Combat/HitImpactSword.wav", false, 1.0f},
		{"assets/audio/Combat/HitImpactSword_ChargedHeavy.wav", false, 1.0f},
		{"assets/audio/Combat/SwordHitsTheBody.wav", false, 1.0f},
		{nullptr, false, 1.0f},
		{nullptr, false, 1.0f},
		{nullptr, false, 1.0f},
		{nullptr, false, 1.0f},
		{nullptr, false, 1.0f},
		{nullptr, false, 1.0f},
		{nullptr, false, 1.0f},
		{nullptr, false, 1.0f}, // Enemy heard footsteps.
		{nullptr, false, 1.0f}, // Enemy saw the player.
	};

	struct VoiceSlot
	{
		IXAudio2SourceVoice* voice = nullptr;
		bool panned = false;
	};
	static constexpr size_t kOneShotVoiceLimit = 4;
	IXAudio2* m_pXAudio2 = nullptr;
	IXAudio2MasteringVoice* m_pMasteringVoice = nullptr;
	std::array<std::array<VoiceSlot, kOneShotVoiceLimit>, SOUND_LABEL_MAX> m_Voices{};
	WAVEFORMATEXTENSIBLE m_wfx[SOUND_LABEL_MAX]{};
	XAUDIO2_BUFFER m_buffer[SOUND_LABEL_MAX]{};
	std::unique_ptr<BYTE[]> m_DataBuffer[SOUND_LABEL_MAX];
	UINT32 m_OutputChannels = 0;
	DWORD m_OutputChannelMask = 0;
	bool m_ComInitialized = false;
	float m_BgmVolume = 0.65f;

	bool IsBgm(SOUND_LABEL label) const;
	float GetDefaultPlaybackVolume(SOUND_LABEL label) const;

	HRESULT LoadWaveFile(SOUND_LABEL label);
	VoiceSlot* AcquireVoice(SOUND_LABEL label);
	HRESULT ApplyPan(VoiceSlot& slot, UINT32 sourceChannels, float pan);

public:
	Sound() = default;
	~Sound();
	Sound(const Sound&) = delete;
	Sound& operator=(const Sound&) = delete;

	// ゲームループ開始前に呼び出すサウンドの初期化処理
	HRESULT Init(void);

	// ゲームループ終了後に呼び出すサウンドの解放処理
	void Uninit(void);

	// 引数で指定したサウンドを再生する
	void RegisterHitWave(SOUND_LABEL label, const std::vector<unsigned char>& wave);
	bool HasSound(SOUND_LABEL label) const;
	void Play(SOUND_LABEL label);
	// pan: -1 は左、0 は既定の出力、1 は右。
	void Play(SOUND_LABEL label, float volume, float pitch, float pan = 0.0f);

	// 引数で指定したサウンドを停止する
	void Stop(SOUND_LABEL label);

	// 引数で指定したサウンドの再生を再開する
	void Resume(SOUND_LABEL label);

	// BGMだけへ適用する全体音量。FootstepなどのSE SourceVoiceには触れない。
	void SetBgmVolume(float volume);
	float GetBgmVolume() const;

};

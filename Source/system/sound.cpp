#include "sound.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>

Sound::~Sound()
{
	Uninit();
}

//=============================================================================
// 初期化
//=============================================================================
HRESULT Sound::Init()
{
	Uninit();
	HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return hr;
	m_ComInitialized = SUCCEEDED(hr);

	hr = XAudio2Create(&m_pXAudio2, 0);
	if (SUCCEEDED(hr)) hr = m_pXAudio2->CreateMasteringVoice(&m_pMasteringVoice);
	if (FAILED(hr))
	{
		Uninit();
		return hr;
	}

	XAUDIO2_VOICE_DETAILS details{};
	m_pMasteringVoice->GetVoiceDetails(&details);
	m_OutputChannels = details.InputChannels;
	if (FAILED(m_pMasteringVoice->GetChannelMask(&m_OutputChannelMask)))
		m_OutputChannelMask = 0;

	for (int i = 0; i < SOUND_LABEL_MAX; i++)
	{
		const SOUND_LABEL label = static_cast<SOUND_LABEL>(i);
		const bool optional = label >= SOUND_LABEL_ATTACK_HIT_LIGHT;
		if (optional && !m_param[i].filename) continue;

		// PlayerとEnemyが共用する剣の風切り音。既存XAudio2のSourceVoiceへ
		// 短いPCMを一度だけ生成して登録し、音量とPitchは再生時に調整する。
		if (label == SOUND_LABEL_ATTACK_SWING)
		{
			constexpr std::uint32_t sampleRate = 44100;
			constexpr float durationSec = 0.24f;
			const std::uint32_t sampleCount = static_cast<std::uint32_t>(sampleRate * durationSec);
			const DWORD dataSize = sampleCount * sizeof(std::int16_t);
			m_DataBuffer[i] = std::make_unique<BYTE[]>(dataSize);
			auto* samples = reinterpret_cast<std::int16_t*>(m_DataBuffer[i].get());
			std::uint32_t noiseState = 0xA51C39E7u;
			float filteredNoise = 0.0f;
			constexpr float pi = 3.14159265358979323846f;
			for (std::uint32_t sampleIndex = 0; sampleIndex < sampleCount; ++sampleIndex)
			{
				const float time = static_cast<float>(sampleIndex) / sampleRate;
				const float t = time / durationSec;
				noiseState ^= noiseState << 13;
				noiseState ^= noiseState >> 17;
				noiseState ^= noiseState << 5;
				const float noise = static_cast<float>(noiseState & 0xffffu) / 32767.5f - 1.0f;
				filteredNoise += (noise - filteredNoise) * (0.10f + 0.30f * t);
				const float envelope = std::sin(pi * std::clamp(t, 0.0f, 1.0f));
				const float sweepFrequency = 420.0f + 980.0f * t;
				const float bladeTone = std::sin(2.0f * pi * sweepFrequency * time) * 0.17f;
				const float value = std::clamp((filteredNoise * 0.90f + bladeTone) * envelope, -1.0f, 1.0f);
				samples[sampleIndex] = static_cast<std::int16_t>(value * 23500.0f);
			}

			WAVEFORMATEX& format = m_wfx[i].Format;
			format.wFormatTag = WAVE_FORMAT_PCM;
			format.nChannels = 1;
			format.nSamplesPerSec = sampleRate;
			format.wBitsPerSample = 16;
			format.nBlockAlign = format.nChannels * format.wBitsPerSample / 8;
			format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
			format.cbSize = 0;
			m_buffer[i].AudioBytes = dataSize;
			m_buffer[i].pAudioData = m_DataBuffer[i].get();
			m_buffer[i].Flags = XAUDIO2_END_OF_STREAM;
			hr = S_OK;
		}
		else
		{
			hr = LoadWaveFile(label);
		}

		auto& voice = m_Voices[i].front().voice;
		if (SUCCEEDED(hr)) hr = m_pXAudio2->CreateSourceVoice(&voice, &m_wfx[i].Format);
		if (FAILED(hr))
		{
			if (!optional)
			{
				Uninit();
				return hr;
			}
			m_DataBuffer[i].reset();
			m_buffer[i] = {};
			m_wfx[i] = {};
			continue;
		}
		voice->SetVolume(GetDefaultPlaybackVolume(label));
	}

	return S_OK;
}

//=============================================================================
// 開放処理
//=============================================================================
void Sound::Uninit(void)
{
	for (int i = 0; i < SOUND_LABEL_MAX; i++)
	{
		for (auto& slot : m_Voices[i])
		{
			if (slot.voice) slot.voice->DestroyVoice();
			slot = {};
		}
		m_DataBuffer[i].reset();
		m_wfx[i] = {};
		m_buffer[i] = {};
	}

	if (m_pMasteringVoice)
	{
		m_pMasteringVoice->DestroyVoice();
		m_pMasteringVoice = nullptr;
	}
	m_OutputChannels = 0;
	m_OutputChannelMask = 0;

	if (m_pXAudio2)
	{
		m_pXAudio2->Release();
		m_pXAudio2 = nullptr;
	}

	// COMの破棄
	if (m_ComInitialized)
	{
		CoUninitialize();
		m_ComInitialized = false;
	}
}

//=============================================================================
// 再生
//=============================================================================
void Sound::Play(SOUND_LABEL label)
{
	if (label < 0 || label >= SOUND_LABEL_MAX) return;
	Play(label, GetDefaultPlaybackVolume(label), 1.0f);
}

bool Sound::HasSound(SOUND_LABEL label) const
{
	return label >= 0 && label < SOUND_LABEL_MAX && m_DataBuffer[label] && m_Voices[label].front().voice;
}

Sound::VoiceSlot* Sound::AcquireVoice(SOUND_LABEL label)
{
	auto& slots = m_Voices[label];
	if (IsBgm(label)) return &slots.front();

	VoiceSlot* empty = nullptr;
	for (auto& slot : slots)
	{
		if (!slot.voice)
		{
			if (!empty) empty = &slot;
			continue;
		}
		XAUDIO2_VOICE_STATE state{};
		slot.voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
		if (state.BuffersQueued == 0) return &slot;
	}

	// 同じ効果音で空きがなければ、再生中の音を優先する。
	if (!empty || FAILED(m_pXAudio2->CreateSourceVoice(&empty->voice, &m_wfx[label].Format))) return nullptr;
	return empty;
}

HRESULT Sound::ApplyPan(VoiceSlot& slot, UINT32 sourceChannels, float pan)
{
	constexpr DWORD frontPair = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
	const bool hasFrontPair = (m_OutputChannelMask & frontPair) == frontPair &&
		m_OutputChannels >= 2 && static_cast<UINT32>(std::popcount(m_OutputChannelMask)) == m_OutputChannels;
	if (pan == 0.0f || !hasFrontPair || (sourceChannels != 1 && sourceChannels != 2))
	{
		if (!slot.panned) return S_OK;
		// 使い回したボイスを、素材本来のチャンネル配置へ戻す。
		const HRESULT hr = slot.voice->SetOutputVoices(nullptr);
		if (SUCCEEDED(hr)) slot.panned = false;
		return hr;
	}

	std::array<float, 2 * 32> matrix{}; // DWORD speaker mask describes at most 32 channels.
	const auto left = std::popcount(m_OutputChannelMask & (SPEAKER_FRONT_LEFT - 1u)) * sourceChannels;
	const auto right = std::popcount(m_OutputChannelMask & (SPEAKER_FRONT_RIGHT - 1u)) * sourceChannels;
	if (sourceChannels == 1)
	{
		matrix[left] = std::sqrt(0.5f * (1.0f - pan));
		matrix[right] = std::sqrt(0.5f * (1.0f + pan));
	}
	else
	{
		// ステレオ素材は中央で左右を保持し、端では両チャンネルを平均する。
		const float towardLeft = (std::max)(-pan, 0.0f);
		const float towardRight = (std::max)(pan, 0.0f);
		matrix[left] = 1.0f - towardRight - 0.5f * towardLeft;
		matrix[left + 1] = 0.5f * towardLeft;
		matrix[right] = 0.5f * towardRight;
		matrix[right + 1] = 1.0f - towardLeft - 0.5f * towardRight;
	}
	const HRESULT hr = slot.voice->SetOutputMatrix(m_pMasteringVoice, sourceChannels, m_OutputChannels, matrix.data());
	if (SUCCEEDED(hr)) slot.panned = true;
	return hr;
}

void Sound::Play(SOUND_LABEL label, float volume, float pitch, float pan)
{
	if (!m_pXAudio2 || !HasSound(label) || !std::isfinite(volume)) return;
	const bool bgm = IsBgm(label);
	if (!bgm && volume <= 0.0f) return;
	auto* slot = AcquireVoice(label);
	if (!slot) return;
	auto* voice = slot->voice;
	if (FAILED(voice->Stop())) return;
	if (bgm && FAILED(voice->FlushSourceBuffers())) return;

	const float balance = std::isfinite(pan) && !bgm ? std::clamp(pan, -1.0f, 1.0f) : 0.0f;
	const float ratio = std::isfinite(pitch) ? std::clamp(pitch, XAUDIO2_MIN_FREQ_RATIO, XAUDIO2_DEFAULT_FREQ_RATIO) : 1.0f;
	if (FAILED(ApplyPan(*slot, m_wfx[label].Format.nChannels, balance)) ||
		FAILED(voice->SetVolume(std::clamp(volume, 0.0f, XAUDIO2_MAX_VOLUME_LEVEL))) ||
		FAILED(voice->SetFrequencyRatio(ratio)) || FAILED(voice->SubmitSourceBuffer(&m_buffer[label])))
		return;

	if (FAILED(voice->Start())) voice->FlushSourceBuffers();
}

//=============================================================================
// 停止
//=============================================================================
void Sound::Stop(SOUND_LABEL label)
{
	if (label < 0 || label >= SOUND_LABEL_MAX) return;
	for (auto& slot : m_Voices[label])
		if (slot.voice) slot.voice->Stop();
}

//=============================================================================
// 一時停止
//=============================================================================
void Sound::Resume(SOUND_LABEL label)
{
	if (label < 0 || label >= SOUND_LABEL_MAX) return;
	for (auto& slot : m_Voices[label])
	{
		if (!slot.voice) continue;
		XAUDIO2_VOICE_STATE state{};
		slot.voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
		if (state.BuffersQueued) slot.voice->Start();
	}
}

bool Sound::IsBgm(SOUND_LABEL label) const
{
	return label == SOUND_LABEL_BGM_TITLE || label == SOUND_LABEL_BGM_EXPLORATION;
}

float Sound::GetDefaultPlaybackVolume(SOUND_LABEL label) const
{
	if (label < 0 || label >= SOUND_LABEL_MAX) return 0.0f;
	const float trackVolume = (std::max)(m_param[static_cast<int>(label)].volume, 0.0f);
	return IsBgm(label) ? trackVolume * m_BgmVolume : trackVolume;
}

void Sound::SetBgmVolume(float volume)
{
	if (!std::isfinite(volume)) return;
	m_BgmVolume = std::clamp(volume, 0.0f, 1.0f);
	for (int i = 0; i < SOUND_LABEL_MAX; ++i)
	{
		const SOUND_LABEL label = static_cast<SOUND_LABEL>(i);
		auto* voice = m_Voices[i].front().voice;
		if (IsBgm(label) && voice)
		{
			voice->SetVolume(GetDefaultPlaybackVolume(label));
		}
	}
}

float Sound::GetBgmVolume() const
{
	return m_BgmVolume;
}



//=============================================================================
// ユーティリティ関数群
//=============================================================================
HRESULT Sound::LoadWaveFile(SOUND_LABEL label)
{
	std::ifstream file(m_param[label].filename, std::ios::binary | std::ios::ate);
	if (!file) return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
	const auto fileSize = file.tellg();
	std::uint32_t riff[3]{};
	if (!file.seekg(0).read(reinterpret_cast<char*>(riff), sizeof(riff)) ||
		riff[0] != 'FFIR' || riff[2] != 'EVAW')
		return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);

	const std::uint64_t end = 8ull + riff[1];
	if (end < sizeof(riff) || fileSize < 0 || end > static_cast<std::uint64_t>(fileSize))
		return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);

	std::uint64_t formatOffset = 0, dataOffset = 0;
	std::uint32_t formatSize = 0, dataSize = 0;
	for (std::uint64_t offset = sizeof(riff); offset + 8 <= end;)
	{
		std::uint32_t chunk[2]{};
		if (!file.seekg(static_cast<std::streamoff>(offset)).read(reinterpret_cast<char*>(chunk), sizeof(chunk)))
			return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
		offset += sizeof(chunk);
		if (chunk[1] > end - offset) return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
		if (chunk[0] == ' tmf' && !formatOffset)
		{
			formatOffset = offset;
			formatSize = chunk[1];
		}
		if (chunk[0] == 'atad' && !dataOffset)
		{
			dataOffset = offset;
			dataSize = chunk[1];
		}
		if (formatOffset && dataOffset) break;
		offset += chunk[1] + (chunk[1] & 1ull);
	}

	WAVEFORMATEXTENSIBLE format{};
	constexpr auto pcmFormatBytes = offsetof(WAVEFORMATEX, cbSize);
	if (formatSize < pcmFormatBytes || formatSize > sizeof(format) ||
		(formatSize > pcmFormatBytes && formatSize < sizeof(WAVEFORMATEX)) ||
		!dataSize || dataSize > XAUDIO2_MAX_BUFFER_BYTES ||
		!file.seekg(static_cast<std::streamoff>(formatOffset)).read(reinterpret_cast<char*>(&format), formatSize))
		return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
	if (format.Format.cbSize > (formatSize < sizeof(WAVEFORMATEX) ? 0 : formatSize - sizeof(WAVEFORMATEX)) ||
		!format.Format.nBlockAlign || dataSize % format.Format.nBlockAlign != 0)
		return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);

	auto data = std::make_unique<BYTE[]>(dataSize);
	if (!file.seekg(static_cast<std::streamoff>(dataOffset)).read(reinterpret_cast<char*>(data.get()), dataSize))
		return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);

	m_wfx[label] = format;
	m_DataBuffer[label] = std::move(data);
	m_buffer[label].AudioBytes = dataSize;
	m_buffer[label].pAudioData = m_DataBuffer[label].get();
	m_buffer[label].Flags = XAUDIO2_END_OF_STREAM;
	m_buffer[label].LoopCount = m_param[label].bLoop ? XAUDIO2_LOOP_INFINITE : 0;
	return S_OK;
}

void Sound::RegisterHitWave(SOUND_LABEL label, const std::vector<unsigned char>& wave)
{
	// C++ で生成するSEは既知の44バイトWAVヘッダーを持つ、44.1kHz mono 16-bit PCM。
	constexpr size_t headerSize = 44;
	if (!m_pXAudio2 || label < SOUND_LABEL_ATTACK_HIT_LIGHT || label >= SOUND_LABEL_MAX ||
		HasSound(label) || wave.size() <= headerSize)
		return;
	const size_t payload = wave.size() - headerSize;
	if (payload > XAUDIO2_MAX_BUFFER_BYTES || payload % 2 != 0) return;
	const auto size = static_cast<UINT32>(payload);
	auto data = std::make_unique<BYTE[]>(size);
	std::memcpy(data.get(), wave.data() + headerSize, size);

	WAVEFORMATEX format{};
	format.wFormatTag = WAVE_FORMAT_PCM;
	format.nChannels = 1;
	format.nSamplesPerSec = 44100;
	format.wBitsPerSample = 16;
	format.nBlockAlign = 2;
	format.nAvgBytesPerSec = 88200;
	if (FAILED(m_pXAudio2->CreateSourceVoice(&m_Voices[label].front().voice, &format))) return;

	m_wfx[label].Format = format;
	m_DataBuffer[label] = std::move(data);
	m_buffer[label].AudioBytes = size;
	m_buffer[label].pAudioData = m_DataBuffer[label].get();
	m_buffer[label].Flags = XAUDIO2_END_OF_STREAM;
}

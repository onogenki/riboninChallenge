#include "Audio.h"
#include "StringUtility.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl.h>
#include <algorithm>
#include <cassert>
#include <utility>

#pragma comment(lib, "xaudio2.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfuuid.lib")

using namespace Microsoft::WRL;

namespace Engine {

class Audio::SourceVoiceCallback final : public IXAudio2VoiceCallback {
public:
	void SetVoice(IXAudio2SourceVoice* voice) { voice_ = voice; }
	IXAudio2SourceVoice* GetVoice() const { return voice_; }
	bool IsFinished() const { return isFinished_.load(std::memory_order_acquire); }
	void MarkFinished() { isFinished_.store(true, std::memory_order_release); }

	void STDMETHODCALLTYPE OnVoiceProcessingPassStart(UINT32) override {}
	void STDMETHODCALLTYPE OnVoiceProcessingPassEnd() override {}
	void STDMETHODCALLTYPE OnStreamEnd() override { MarkFinished(); }
	void STDMETHODCALLTYPE OnBufferStart(void*) override {}
	void STDMETHODCALLTYPE OnBufferEnd(void*) override { MarkFinished(); }
	void STDMETHODCALLTYPE OnLoopEnd(void*) override {}
	void STDMETHODCALLTYPE OnVoiceError(void*, HRESULT) override { MarkFinished(); }

private:
	IXAudio2SourceVoice* voice_ = nullptr;
	std::atomic_bool isFinished_ = false;
};

// 音声装置の途中失敗を呼び出し元へ返し、未準備のままBGM再生へ進ませません。
bool Audio::Initialize()
{
	//初期化処理
	HRESULT result = XAudio2Create(&xAudio2_, 0, XAUDIO2_DEFAULT_PROCESSOR);
	if (FAILED(result)) {
		return false;
	}

	result = xAudio2_->CreateMasteringVoice(&masterVoice_);
	if (FAILED(result)) {
		xAudio2_.Reset();
		return false;
	}

	result = MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET);
	if (FAILED(result)) {
		masterVoice_->DestroyVoice();
		masterVoice_ = nullptr;
		xAudio2_.Reset();
		return false;
	}
	return true;
}

// 音源をPCMへ読み込み、成功したデータだけを共有キャッシュへ登録します。ここでは再生しません。
bool Audio::LoadFile(const std::string& filename)
{

	// 既に読み込み済みなら何もしない（二重読み込み防止）
	if (soundDatas_.find(filename) != soundDatas_.end()) {
		return true;
	}

	HRESULT result;

	// ファイルパスをワイド文字列に変換
	std::wstring filePathW = StringUtility::ConvertString(filename);

	//SourceReader作成
	ComPtr<IMFSourceReader> pReader;
	result = MFCreateSourceReaderFromURL(filePathW.c_str(), nullptr, &pReader);
	if (FAILED(result)) {
		return false;
	}

	//PCM形式にフォーマット指定する
	// Media Foundationの特殊なストリーム番号を、APIが受け取るDWORDとして明示します。
	const DWORD audioStreamIndex = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
	ComPtr<IMFMediaType> pPCMType;
	result = MFCreateMediaType(&pPCMType);
	if (FAILED(result)) {
		return false;
	}
	if (FAILED(pPCMType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio)) ||
		FAILED(pPCMType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM))) {
		return false;
	}
	result = pReader->SetCurrentMediaType(audioStreamIndex, nullptr, pPCMType.Get());
	if (FAILED(result)) {
		return false;
	}

	//実際にセットされたメディアタイプを取得する
	ComPtr<IMFMediaType>pOutType;
	result = pReader->GetCurrentMediaType(audioStreamIndex, &pOutType);
	if (FAILED(result)) {
		return false;
	}

	//Waveフォーマットを取得する
	WAVEFORMATEX* waveFormat = nullptr;
	result = MFCreateWaveFormatExFromMFMediaType(pOutType.Get(), &waveFormat, nullptr);
	// Media Foundationが返す領域を、成功・失敗のどちらでも専用の解放方法で戻します。
	const std::unique_ptr<WAVEFORMATEX, decltype(&CoTaskMemFree)> ownedWaveFormat(waveFormat, &CoTaskMemFree);
	if (FAILED(result) || !waveFormat) {
		return false;
	}

	//コンテナに格納する音声データ
	SoundData soundData = {};
	soundData.wfex = *waveFormat;
	// Waveフォーマットの領域はownedWaveFormatが解放します。

	while (true)
	{
		ComPtr<IMFSample> pSample;
		DWORD streamIndex = 0, flags = 0;
		LONGLONG llTimeStamp = 0;
		//サンプルを読み込む
		result = pReader->ReadSample(audioStreamIndex, 0, &streamIndex, &flags, &llTimeStamp, &pSample);
		if (FAILED(result)) {
			return false;
		}
		//ストリームの末尾に達したら抜ける
		if (flags & MF_SOURCE_READERF_ENDOFSTREAM)break;

		if (pSample)
		{
			ComPtr<IMFMediaBuffer> pBuffer;
			//サンプルに含まれるサウンドデータのバッファを一繋ぎにして取得
			if (FAILED(pSample->ConvertToContiguousBuffer(&pBuffer)) || !pBuffer) {
				return false;
			}

			BYTE* pData = nullptr;//データ読み取りポインタ
			DWORD maxLength = 0, currentLength = 0;
			//バッファの読み込み時にロック
			if (FAILED(pBuffer->Lock(&pData, &maxLength, &currentLength))) {
				return false;
			}
			// 追加中に例外が起きてもMedia Foundationのロックを解除します。
			const auto unlockBuffer = [](IMFMediaBuffer* buffer) { if (buffer) { buffer->Unlock(); } };
			std::unique_ptr<IMFMediaBuffer, decltype(unlockBuffer)> lockedBuffer(pBuffer.Get(), unlockBuffer);
			//バッファの末尾にデータを追加
			// 空サンプルではnullポインタを参照せず、読めないサンプルも登録しません。
			const bool hasReadableData = pData != nullptr || currentLength == 0;
			if (hasReadableData && currentLength > 0) {
				soundData.buffer.insert(soundData.buffer.end(), pData, pData + currentLength);
			}
			lockedBuffer.release();
			const HRESULT unlockResult = pBuffer->Unlock();
			if (!hasReadableData || FAILED(unlockResult)) {
				return false;
			}
		}
	}

	// デコード結果が空なら、再生不能な音源を読込済みキャッシュへ残しません。
	if (soundData.buffer.empty()) {
		return false;
	}
	soundDatas_.emplace(filename, std::move(soundData));
	return true;
}

void Audio::Update()
{
	ReleaseFinishedVoices();
}

// 再生中のVoiceを先に破棄し、その後で音源とXAudio2の所有資源を解放します。
void Audio::Unload()
{
	std::vector<ActiveVoice> activeVoices;
	{
		std::scoped_lock lock(sourceVoiceMutex_);
		activeVoices.swap(sourceVoiceCallbacks_);
	}
	for (const ActiveVoice& activeVoice : activeVoices) {
		const std::shared_ptr<SourceVoiceCallback>& callback = activeVoice.callback;
		if (!callback || !callback->GetVoice()) {
			continue;
		}
		IXAudio2SourceVoice* voice = callback->GetVoice();
		voice->Stop();
		voice->DestroyVoice();
	}
	//バッファのメモリを解放
	soundDatas_.clear();
	// SourceVoiceが残ったまま親Voiceを破棄しないよう、最後に音声装置を閉じます。
	if (masterVoice_) {
		masterVoice_->DestroyVoice();
		masterVoice_ = nullptr;
	}
	xAudio2_.Reset();
}

// 単発の効果音は、従来どおり再生終了後に自動で破棄します。
bool Audio::PlayWave(const std::string& filename, float volume)
{
	return PlayWaveInternal(filename, false, volume) != kInvalidVoiceId;
}

// BGM用に、停止されるまで同じ音を繰り返すVoiceを作成します。
Audio::VoiceId Audio::PlayWaveLoop(const std::string& filename, float volume)
{
	return PlayWaveInternal(filename, true, volume);
}

// 単発音とループ音のどちらにも共通する、XAudio2 Voice生成処理です。
Audio::VoiceId Audio::PlayWaveInternal(
	const std::string& filename,
	bool isLooping,
	float volume)
{
	HRESULT result;

	// 本棚から音声データを探し出す
	auto soundIt = soundDatas_.find(filename);
	if (!xAudio2_ || soundIt == soundDatas_.end()) {
		return kInvalidVoiceId;
	}
	SoundData& soundData = soundIt->second;

	//波形フォーマットを先にSourceVoiceの生成
	auto callback = std::make_shared<SourceVoiceCallback>();
	IXAudio2SourceVoice* pSourceVoice = nullptr;
	result = xAudio2_->CreateSourceVoice(&pSourceVoice, &soundData.wfex, 0, XAUDIO2_DEFAULT_FREQ_RATIO, callback.get());
	if (FAILED(result)) {
		return kInvalidVoiceId;
	}
	// 登録が完了するまで生成直後のVoiceを所有し、失敗や例外でも破棄します。
	const auto destroyVoice = [](IXAudio2SourceVoice* voice) { if (voice) { voice->DestroyVoice(); } };
	std::unique_ptr<IXAudio2SourceVoice, decltype(destroyVoice)> pendingVoice(pSourceVoice, destroyVoice);
	callback->SetVoice(pSourceVoice);

	//再生する波形データの設定
	XAUDIO2_BUFFER buf{};
	buf.pAudioData = soundData.buffer.data();
	buf.AudioBytes = static_cast<UINT32>(soundData.buffer.size());
	buf.Flags = isLooping ? 0 : XAUDIO2_END_OF_STREAM;
	buf.LoopCount = isLooping ? XAUDIO2_LOOP_INFINITE : 0;

	//波形データの再生
	result = pSourceVoice->SubmitSourceBuffer(&buf);
	if (FAILED(result)) {
		return kInvalidVoiceId;
	}
	pSourceVoice->SetVolume(std::clamp(volume, 0.0f, 1.0f));
	VoiceId voiceId = kInvalidVoiceId;
	{
		std::scoped_lock lock(sourceVoiceMutex_);
		voiceId = nextVoiceId_++;
		sourceVoiceCallbacks_.push_back({ voiceId, callback });
	}
	// 登録後の破棄は既存のStopWave・Update・Unloadが担当します。
	pendingVoice.release();
	result = pSourceVoice->Start();
	if (FAILED(result)) {
		callback->MarkFinished();
		ReleaseFinishedVoices();
		return kInvalidVoiceId;
	}
	return voiceId;
}

// 指定番号のVoiceだけを止め、ほかの効果音やBGMは残します。
bool Audio::StopWave(VoiceId voiceId)
{
	std::shared_ptr<SourceVoiceCallback> callback;
	{
		std::scoped_lock lock(sourceVoiceMutex_);
		const auto found = std::find_if(
			sourceVoiceCallbacks_.begin(),
			sourceVoiceCallbacks_.end(),
			[voiceId](const ActiveVoice& activeVoice) { return activeVoice.id == voiceId; });
		if (found == sourceVoiceCallbacks_.end()) {
			return false;
		}
		callback = found->callback;
		sourceVoiceCallbacks_.erase(found);
	}
	if (!callback || !callback->GetVoice()) {
		return false;
	}
	callback->GetVoice()->Stop();
	callback->GetVoice()->FlushSourceBuffers();
	callback->GetVoice()->DestroyVoice();
	return true;
}

// Voice番号を使って、再生途中でも音量を変更します。
bool Audio::SetVoiceVolume(VoiceId voiceId, float volume)
{
	const std::shared_ptr<SourceVoiceCallback> callback = FindVoiceCallback(voiceId);
	return callback && callback->GetVoice() &&
		SUCCEEDED(callback->GetVoice()->SetVolume(std::clamp(volume, 0.0f, 1.0f)));
}

// 一時停止はVoiceを破棄せず、ResumeWaveで同じ位置から再開します。
bool Audio::PauseWave(VoiceId voiceId)
{
	const std::shared_ptr<SourceVoiceCallback> callback = FindVoiceCallback(voiceId);
	return callback && callback->GetVoice() && SUCCEEDED(callback->GetVoice()->Stop());
}

// PauseWaveで止めたVoiceを、先頭からではなく停止位置から再開します。
bool Audio::ResumeWave(VoiceId voiceId)
{
	const std::shared_ptr<SourceVoiceCallback> callback = FindVoiceCallback(voiceId);
	return callback && callback->GetVoice() && SUCCEEDED(callback->GetVoice()->Start());
}

// 効果音が終了済み、またはStopWave済みならfalseを返します。
bool Audio::IsVoicePlaying(VoiceId voiceId) const
{
	std::scoped_lock lock(sourceVoiceMutex_);
	const auto found = std::find_if(
		sourceVoiceCallbacks_.begin(),
		sourceVoiceCallbacks_.end(),
		[voiceId](const ActiveVoice& activeVoice) { return activeVoice.id == voiceId; });
	return found != sourceVoiceCallbacks_.end() &&
		found->callback && !found->callback->IsFinished();
}

// 非破壊のVoice操作で同じ番号検索を使い、未登録ならnullptrで呼び出し元へ返します。
std::shared_ptr<Audio::SourceVoiceCallback> Audio::FindVoiceCallback(VoiceId voiceId) const
{
	std::scoped_lock lock(sourceVoiceMutex_);
	const auto found = std::find_if(
		sourceVoiceCallbacks_.begin(),
		sourceVoiceCallbacks_.end(),
		[voiceId](const ActiveVoice& activeVoice) { return activeVoice.id == voiceId; });
	return found != sourceVoiceCallbacks_.end() ? found->callback : nullptr;
}

// Callbackは終了フラグだけを立て、実際のVoice破棄はゲーム側のUpdateでまとめて行います。
void Audio::ReleaseFinishedVoices()
{
	std::vector<std::shared_ptr<SourceVoiceCallback>> callbacksToRelease;
	{
		std::scoped_lock lock(sourceVoiceMutex_);
		for (auto it = sourceVoiceCallbacks_.begin(); it != sourceVoiceCallbacks_.end();) {
			if (it->callback && it->callback->IsFinished()) {
				callbacksToRelease.push_back(std::move(it->callback));
				it = sourceVoiceCallbacks_.erase(it);
			} else {
				++it;
			}
		}
	}

	for (const auto& callback : callbacksToRelease) {
		callback->GetVoice()->DestroyVoice();
	}
}

} // namespace Engine

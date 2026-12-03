#include "Framework.h"
#include "Logger.h"

#include <filesystem>
#include <chrono>
#include <algorithm>
#include <exception>
#include <fstream>
#include <format>
#include <mfapi.h>
#include <cassert>
#include <dbghelp.h>
#include <strsafe.h>
#include <system_error>
#include <stdexcept>

#include "TextureManager.h"
#include "ModelManager.h"
#include "ParticleManager.h"
#include "GPUParticle.h"
#include "PostEffect.h"
#include "Audio.h"
#include "AbstractSceneFactory.h"
#include "CaptureManager.h"

#pragma comment(lib, "Dbghelp.lib")

namespace {
void AlignWorkingDirectoryToResources()
{
	std::error_code errorCode;
	std::filesystem::path directory = std::filesystem::current_path(errorCode);
	if (errorCode) {
		return;
	}

	while (!directory.empty()) {
		const std::filesystem::path directResources = directory / "resources" / "shaders";
		if (std::filesystem::exists(directResources, errorCode) && !errorCode) {
			std::filesystem::current_path(directory, errorCode);
			return;
		}
		errorCode.clear();

		const std::filesystem::path projectDirectory = directory / "project";
		const std::filesystem::path projectResources = projectDirectory / "resources" / "shaders";
		if (std::filesystem::exists(projectResources, errorCode) && !errorCode) {
			std::filesystem::current_path(projectDirectory, errorCode);
			return;
		}
		errorCode.clear();

		if (directory == directory.root_path()) {
			break;
		}
		directory = directory.parent_path();
	}
}
}

// クラッシュごとに別名でDumpを保存し、書込失敗の空ファイルを成功記録として残しません。
static LONG WINAPI ExportDump(EXCEPTION_POINTERS* exception)
{
	SYSTEMTIME time{};
	GetLocalTime(&time);
	const DWORD processId = GetCurrentProcessId();
	const DWORD threadId = GetCurrentThreadId();
	wchar_t filePath[MAX_PATH]{};
	CreateDirectoryW(L"./Dumps", nullptr);
	const HRESULT pathResult = StringCchPrintfW(
		filePath, MAX_PATH,
		L"./Dumps/%04u-%02u%02u-%02u%02u%02u-%03u-%lu-%lu.dmp",
		time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute,
		time.wSecond, time.wMilliseconds, processId, threadId);
	if (FAILED(pathResult)) {
		return EXCEPTION_EXECUTE_HANDLER;
	}
	// 既存のDumpを上書きせず、今回のクラッシュだけに対応するファイルを作ります。
	HANDLE dumpFileHandle = CreateFileW(
		filePath, GENERIC_READ | GENERIC_WRITE,
		FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_NEW,
		FILE_ATTRIBUTE_NORMAL, nullptr);
	if (dumpFileHandle == INVALID_HANDLE_VALUE) {
		return EXCEPTION_EXECUTE_HANDLER;
	}
	MINIDUMP_EXCEPTION_INFORMATION minidumpInformation{};
	minidumpInformation.ThreadId = threadId;
	minidumpInformation.ExceptionPointers = exception;
	// ExceptionPointersはこの関数を呼んだ同じプロセスのメモリを指します。
	minidumpInformation.ClientPointers = FALSE;
	const BOOL written = MiniDumpWriteDump(
		GetCurrentProcess(), processId, dumpFileHandle, MiniDumpNormal,
		&minidumpInformation, nullptr, nullptr);
	CloseHandle(dumpFileHandle);
	if (!written) {
		DeleteFileW(filePath);
	}
	return EXCEPTION_EXECUTE_HANDLER;
}

void Framework::Initialize()
{
	AlignWorkingDirectoryToResources();

	//ログのディレクトリを用意
	std::filesystem::create_directory("logs");

	//ここからファイルを作成し
	//現在時刻を取得(UTC時刻)
	std::chrono::system_clock::time_point now = std::chrono::system_clock::now();
	//ログファイルの名前にコンマ何秒はいらないので削って秒にする
	std::chrono::time_point<std::chrono::system_clock, std::chrono::seconds>
		nowSeconds = std::chrono::time_point_cast<std::chrono::seconds>(now);
	//日本時間(pcの設定時間)に変換
	std::chrono::zoned_time localTime{ std::chrono::current_zone(),nowSeconds };
	//formatを使って年月日_時分秒の文字列に変換
	std::string dateString = std::format("{:%Y%m%d_%H%M%S}", localTime);
	//時刻を使ってファイル名を決定
	std::string logFilePath = std::string("logs/") + dateString + ".log";
	//ファイルを作って書き込み準備
	Logger::SetLogPath(logFilePath);

	Logger::Log("\nHello DirectX!\n");

	winApp_ = std::make_unique<Engine::WinApp>();
	// Windowが作れなければ、無効なHandleをDirectXとInputへ渡さず終了します。
	if (!winApp_->Initialize()) {
		RequestEnd(1);
		return;
	}

	// GPU資源の生成失敗も後段と同じ終了経路へ渡し、未完成のHeapやRTVを使いません。
	try {
		//DirectXの初期化
		dxCommon_ = Engine::DirectXCommon::GetInstance();
		dxCommon_->Initialize(winApp_.get());

		//SRVマネージャの初期化
		srvManager_ = Engine::SrvManager::GetInstance();
		srvManager_->Initialize(dxCommon_);
		// RenderTextureをShaderから読めるよう、SrvManager初期化後にSRVを生成する
		dxCommon_->CreateRenderTextureSRV(srvManager_);
		Engine::TextureManager::GetInstance()->Initialize(dxCommon_, srvManager_);
		// 失敗した資源の後続を初期化しないため、Sceneが必要とする共通部品を順に準備します。
		// RenderTextureをSwapChainへコピーするPostEffectを初期化する
		PostEffect::GetInstance()->Initialize(dxCommon_, srvManager_);
		Engine::ModelManager::GetInstance()->Initialize(dxCommon_);
		Engine::ParticleManager::GetInstance()->Initialize(dxCommon_, srvManager_);
		Engine::GPUParticle::GetInstance()->Initialize(dxCommon_, srvManager_);
		if (!Engine::Audio::GetInstance()->Initialize()) {
			throw std::runtime_error("Audio initialization failed.");
		}
		isAudioInitialized_ = true;

		// 入力とImGuiは描画資源の準備後に従来どおり初期化します。
		input_ = Engine::Input::GetInstance();
		input_->Initialize(winApp_.get());
		imGuiManager_ = ImGuiManager::GetInstance();
		imGuiManager_->Initialize(winApp_.get(), dxCommon_, srvManager_);
		isImGuiInitialized_ = true;
		Engine::CaptureManager::GetInstance()->Initialize();
	} catch (const std::exception& error) {
		// GPU資源・必須画像・Shaderが欠けた時は、次の初期化とScene開始を止めます。
		Logger::Log(std::string("Framework initialization failed: ") + error.what());
		RequestEnd(1);
	}

	// クラッシュ時にExportDumpを呼ぶように登録
	SetUnhandledExceptionFilter(ExportDump);
}

// SceneFactoryを先に所有し、SceneManagerが参照する間は破棄されないようにします。
void Framework::SetSceneFactory(std::unique_ptr<AbstractSceneFactory> sceneFactory)
{
	sceneFactory_ = std::move(sceneFactory);
	Engine::SceneManager::GetInstance()->SetSceneFactory(sceneFactory_.get());
}

// 終了判定と終了コードを一緒に更新し、派生先が内部状態を書き換えないようにします。
void Framework::RequestEnd(int exitCode)
{
	exitCode_ = exitCode;
	endRequest_ = true;
}

// 終了メッセージを受けたフレームでは、破棄済みWindowを使う更新へ進みません。
// 資源のReloadと処理時間が落ち着くまで入力を止め、更新と描画は続けます。
void Framework::UpdateReloadInteraction()
{
	const auto now = std::chrono::steady_clock::now();
	const double frameSeconds = previousFrameTime_ == std::chrono::steady_clock::time_point{}
		? normalFrameSeconds_ : std::chrono::duration<double>(now - previousFrameTime_).count();
	previousFrameTime_ = now;
	const bool queued = Engine::ModelManager::GetInstance()->IsReloadQueued() ||
		Engine::TextureManager::GetInstance()->IsReloadQueued();
	if (queued) {
		reloadInteractionBlocked_ = true;
		stableFrameSeconds_ = 0.0;
	} else if (reloadInteractionBlocked_) {
		// 環境ごとの通常速度を考慮し、短い停止時間が連続した時だけ解除します。
		const double limit = (std::max)(0.05, normalFrameSeconds_ * 1.75);
		stableFrameSeconds_ = frameSeconds <= limit ? stableFrameSeconds_ + frameSeconds : 0.0;
		if (stableFrameSeconds_ >= 0.75) { reloadInteractionBlocked_ = false; }
	} else {
		const double sample = std::clamp(frameSeconds, 1.0 / 240.0, 0.5);
		normalFrameSeconds_ += (sample - normalFrameSeconds_) * 0.05;
	}
	input_->SetInteractionBlocked(reloadInteractionBlocked_);
	imGuiManager_->SetReloadInteractionBlocked(reloadInteractionBlocked_);
}

void Framework::Update()
{
	// Windowを閉じた後のResize・Input・Scene更新を避けるため、ここで戻ります。
	if (winApp_->ProcessMessage()) {
		RequestEnd();
		return;
	}
	// Resize失敗時は古い描画先へ描画せず、後続のInput・Scene更新も止めます。
	try {
		dxCommon_->ResizeIfNeeded();
	} catch (const std::exception& error) {
		Logger::Log(std::string("Framework resize failed: ") + error.what());
		RequestEnd(1);
		return;
	}
	UpdateReloadInteraction();
	input_->Update();
	Engine::Audio::GetInstance()->Update();
	PostEffect::GetInstance()->Update(dxCommon_->GetDeltaTime());
	// 強制Reload中は旧来の「全Model→全Texture」の順序を保ち、各フレームに一件だけ進めます。
	Engine::ModelManager* modelManager = Engine::ModelManager::GetInstance();
	Engine::TextureManager* textureManager = Engine::TextureManager::GetInstance();
	if (modelManager->IsReloadQueued()) {
		modelManager->UpdateHotReload();
	} else if (textureManager->IsReloadQueued()) {
		textureManager->UpdateHotReload();
	} else {
		// 強制Reload以外は、従来どおりTextureとModelの順に保存時刻を確認します。
		textureManager->UpdateHotReload();
		modelManager->UpdateHotReload();
	}

	//マネージャーにシーンの更新(と切り替え)を任せる
	Engine::SceneManager::GetInstance()->Update();
}

// Sceneを先に終了し、共有資源は使う側から作成時と逆の順で解放します。
void Framework::Finalize()
{

	Engine::SceneManager::GetInstance()->FinalizeCurrentScene();
	Engine::SceneManager::GetInstance()->SetSceneFactory(nullptr);

	Engine::CaptureManager::GetInstance()->Finalize();
	if (isImGuiInitialized_) {
		imGuiManager_->Finalize();
		isImGuiInitialized_ = false;
	}
	Engine::GPUParticle::GetInstance()->Finalize();
	Engine::ParticleManager::GetInstance()->Finalize();
	Engine::ModelManager::GetInstance()->Finalize();
	PostEffect::GetInstance()->Finalize();
	Engine::TextureManager::GetInstance()->Finalize();
	if (isAudioInitialized_) {
		Engine::Audio::GetInstance()->Unload();
		// Audio::Initializeで開始したMedia Foundationは、音源の解放後に終了します。
		MFShutdown();
		isAudioInitialized_ = false;
	}

	if (winApp_) {
		winApp_->Finalize();
	}

	//シーンファクトリー解放
	sceneFactory_.reset();
	winApp_.reset();
}

// 終了理由を資源解放前に取り出し、WinMainへ伝えます。
// 描画・GPU待ちの失敗は記録して終了し、未完成のフレームを次のUpdateへ渡しません。
int Framework::Run()
{
	//ゲームの初期化
	Initialize();

	// 初期化失敗を受け取った時は、未完成のSceneを更新・描画せず解放へ進みます。
	while (!IsEndRequest()) //ゲームループ
	{
		try {
			//毎フレーム更新
			Update();
			//終了リクエストがきたら抜ける
			if (IsEndRequest())
			{
				break;
			}
			//描画
			Draw();
		} catch (const std::exception& error) {
			Logger::Log(std::string("Framework frame failed: ") + error.what());
			RequestEnd(1);
			break;
		}
	}
	// WinAppはFinalizeで解放されるため、先に終了コードを保存します。
	const int result = exitCode_ != 0 ? exitCode_ : (winApp_ ? winApp_->GetQuitCode() : 0);
	//ゲームの終了
	try {
		Finalize();
	} catch (const std::exception& error) {
		Logger::Log(std::string("Framework finalization failed: ") + error.what());
		return 1;
	}
	return result;
}

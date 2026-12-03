#pragma once
#include "Object3d.h"
#include "Sprite.h"
#include <array>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace Engine { class Camera; }

// ImGui上でリソース棚とシーン内オブジェクトの編集UIを構築する。
// 実データの追加・削除はコールバックでDebugSceneへ委譲する。
class SceneEditor
{
public:
	enum class TransformTool
	{
		Move,
		Rotate,
		Scale,
	};

	struct ViewportObject {
		std::string label;
		Engine::Object3d* object = nullptr;
		// 所有者が変更を反映する物はモデルを直接変更せず、移動だけ通知します。
		bool ownerHandlesMove = false;
	};

	struct ViewportState {
		int selectedIndex = -1;
		TransformTool tool = TransformTool::Move;
		int activeAxis = -1;
		bool isDragging = false;
		float dragScreenDirectionX = 0.0f;
		float dragScreenDirectionY = 0.0f;
		Vector3 dragWorldDirection{};
	};

	struct ViewportOptions {
		Engine::Camera* camera = nullptr;
		std::vector<ViewportObject> objects;
		std::function<void(int)> onSelectionChanged;
		std::function<void(int, const Transform&)> onTransformChanged;
	};

	struct SpriteViewportObject {
		std::string label;
		Engine::Sprite* sprite = nullptr;
	};

	struct SpriteViewportState {
		int selectedIndex = -1;
		TransformTool tool = TransformTool::Move;
		int activeAxis = -1;
		bool isDragging = false;
		float previousMouseAngle = 0.0f;
	};

	struct SpriteViewportOptions {
		std::vector<SpriteViewportObject> sprites;
		std::function<void(int)> onSelectionChanged;
		std::function<void(int, const Vector2&, float, const Vector2&)> onTransformChanged;
	};

	struct ShelfEntry {
		// resources配下で見つけたモデルまたはテクスチャ1件の表示情報。
		std::string fileName;
		std::string displayName;
		std::string textureFilePath;
		bool hasMesh = false;
		bool hasAnimation = false;
		bool canLoad = false;
		bool isTexture = false;
		// 棚の画像は準備が終わるまで使用せず、失敗時も空のSRVを参照しません。
		bool textureReady = false;
		bool textureFailed = false;
		unsigned int textureSrvIndex = 0;
		Vector2 textureSize{};
		std::vector<std::pair<Vector3, Vector3>> thumbnailLines;
		std::vector<std::array<Vector3, 3>> thumbnailTriangles;
		Vector3 thumbnailCenter{};
		float thumbnailRadius = 1.0f;
	};

	enum class ShelfFilter { All, Models, Textures };

	struct ShelfState {
		// 表示対象は棚ごとに持ち、StageとDebugが互いの選択を変えないようにします。
		ShelfFilter filter = ShelfFilter::All;
		// スキャン結果と、UI上で現在選択されている項目を保持する。
		std::vector<ShelfEntry> entries;
		std::string selectedEntry;
		std::string message;
	};

	struct ShelfCallbacks {
		// リソースを追加・プレビューするためにシーン側が提供する処理。
		std::string sceneLabel = "Scene";
		size_t addedModelCount = 0;
		size_t addedTextureCount = 0;
		std::function<bool(const std::string&)> addModel;
		std::function<bool(const std::string&)> addTexture;
		// Drop位置に置く必要があるSceneだけが設定する、画面座標付きの追加処理です。
		std::function<bool(const std::string&, float, float)> addModelAtDropPosition;
		std::function<bool(const std::string&, float, float)> addTextureAtDropPosition;
		std::function<void()> clearAdded;
		std::function<bool(const ShelfEntry&)> previewEntry;
		std::function<void()> afterAdd;
		std::function<void()> drawExtraToolbar;
		std::function<void()> drawExtraStatus;
		bool previewOnDoubleClick = false;
	};

	struct InspectorOptions {
		// インスペクターが直接編集するシーンデータとUI制御用の設定。
		const char* description = nullptr;
		std::vector<std::unique_ptr<Engine::Sprite>>* sprites = nullptr;
		std::vector<std::unique_ptr<Engine::Object3d>>* normalObjects = nullptr;
		std::vector<std::unique_ptr<Engine::Object3d>>* animationObjects = nullptr;
		Engine::Object3d::DirectionalLight* directionalLight = nullptr;
		Engine::Object3d::PointLight* pointLight = nullptr;
		Engine::Object3d::SpotLight* spotLight = nullptr;
		size_t addedSpriteCount = 0;
		size_t protectedSpriteCount = 0;
		size_t protectedNormalObjectCount = 0;
		size_t protectedAnimationObjectCount = 0;
		int forcedSpriteIndex = -1;
		int forcedNormalIndex = -1;
		int forcedAnimationIndex = -1;
		bool selectSpriteTab = false;
		bool selectModelTab = false;
		bool forceDock = false;
		std::function<void(size_t)> removeSprite;
		std::function<void(bool animationObject, size_t index)> onModelRemoved;
		std::function<void()> drawHeader;
		std::function<void()> drawExtraTabs;
	};

	// resources配下を調べ、棚へ表示するモデル・テクスチャを更新する。
	static void ScanResourceShelf(ShelfState& state);
	// 選択した画像を優先し、棚のプレビューを一件ずつ準備する。
	static void PrepareOneShelfTexture(ShelfState& state);
	// モデル棚を描画し、追加・プレビュー操作をコールバックへ渡す。
	static void DrawModelShelf(ShelfState& state, const ShelfCallbacks& callbacks);
	// Game View上へのドラッグ&ドロップを処理する。
	static void HandleShelfDropOnEditView(ShelfState& state, const ShelfCallbacks& callbacks);
	// Edit View上で3Dオブジェクトを選択し、移動・回転・拡縮ギズモを操作する。
	static void DrawViewportEditor(ViewportState& state, const ViewportOptions& options);
	// 選択済みスプライト、モデル、ライトを編集するインスペクターを描画する。
	// Edit View上で2Dスプライトを選択し、移動・回転・サイズを編集します。
	static void DrawSpriteViewportEditor(SpriteViewportState& state, const SpriteViewportOptions& options);
	// 表示中のScene View上で、右・中ボタンとホイールによる安全なカメラ操作を行います。
	static void UpdateViewportCamera(Engine::Camera* camera, bool inputBlocked = false);
	static void DrawInspector(const InspectorOptions& options);
};

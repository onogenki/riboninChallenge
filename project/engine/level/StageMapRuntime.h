#pragma once

#include "Collider.h"
#include "LevelLoader.h"
#include "Object3d.h"
#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

class Object3dRenderContext;
namespace Engine { class Object3dCommon; }
namespace Engine { class Camera; }

// LevelLoaderが読んだ通常3Dモデルを、ゲーム中のObject3dとして管理するクラスです。
// Player、Camera、鏡などのゲーム固有処理は持たず、Stage番号に関係なく共通利用できます。
class StageMapRuntime
{
public:
	// JSONまたはCSVの一件と、実行中のモデル・当たり判定を結び付けます。
	struct RuntimeObject
	{
		// JSONまたはCSV上のnameです。Editorで対象を見分けるために使います。
		std::string sourceName;
		// JSON上のtagです。SceneがCameraBoundaryなどの役割で振り分けるために使います。
		std::string tag;
		// 画面に描画する3Dモデルです。
		std::unique_ptr<Engine::Object3d> visual;
		// 中間地点に指定された状態別モデル。空の状態は通常モデルを使います。
		std::array<std::unique_ptr<Engine::Object3d>, 3> checkpointVisuals{};
		int checkpointVisualState = 0;
		Engine::Object3d* GetDisplayVisual() const {
			const auto& selected = checkpointVisuals[static_cast<size_t>(checkpointVisualState)];
			return selected ? selected.get() : visual.get();
		}
		// モデルのTransformを反映して、実際に衝突判定へ使うOBB Colliderです。
		ObbCollider collider{};
		// trueならBOX Colliderが設定されています。
		bool hasBoxCollider = false;
		// 制御点移動を始める前のモデル位置です。
		Vector3 pathBasePosition{};
		// JSONに書いた移動経路の点です。
		std::vector<Vector3> controlPoints;
		// 一秒あたりに移動経路を進む速さです。
		float pathSpeed = 1.0f;
		// 現在、移動経路のどこまで進んだかを表します。
		float pathProgress = 0.0f;
		// trueなら終点に着いた後、始点へ戻って繰り返します。
		bool pathLoop = true;

		// Playerなどが配置物のColliderへ判定を依頼する時に使います。
		const ObbCollider& GetCollider() const { return collider; }
		// Sceneの床・壁一覧やLaser遮蔽へ渡す、同期済みのOBB形状データを返します。
		const MyMath::OBB& GetObb() const { return collider.GetShape(); }
	};

	// モデル名から完成済みObjectを返す、呼出し元の生成関数です。
	using CreateObjectFunction = std::function<std::unique_ptr<Engine::Object3d>(const std::string& modelName)>;
	// @brief 呼出し元のFactory関数で通常3D配置物を仮生成し、全件成功後だけ採用します。
	// @param objectDataList JSON・CSVから分類された配置データです。nullptrの要素は失敗扱いです。
	// @param createObject モデル名から完成済みObjectを作る有効な関数です。
	// @return 全件を生成できた時だけtrueです。失敗時は旧配置を保持します。
	bool Rebuild(
		const std::vector<const LevelLoader::ObjectData*>& objectDataList,
		const CreateObjectFunction& createObject);
	// @brief 共通描画設定を借り、Object3dFactoryで全モデルを仮生成してから採用します。
	// @param objectDataList JSON・CSVから分類された配置データです。
	// @param object3dCommon Factoryがモデルを描画可能にするための共通設定です。所有しません。
	// @return 共通設定があり、全件を生成できた時だけtrueです。失敗時は旧配置を保持します。
	bool Rebuild(
		const std::vector<const LevelLoader::ObjectData*>& objectDataList,
		Engine::Object3dCommon* object3dCommon);
	// @brief 既存モデルを作り直さず、Editorで変更したTransformなどだけを反映します。
	// @param objectDataList 実行中モデルのsourceNameと照合する配置データです。対応のないモデルは維持します。
	void ApplyEdits(const std::vector<const LevelLoader::ObjectData*>& objectDataList);
	// @brief control_pointsを持つモデルを動かし、移動後のColliderを同期します。
	// @param deltaTime 前回の更新からの経過秒です。SceneがGame View中だけ渡します。
	void UpdatePaths(float deltaTime);
	// @brief Sceneが一度作ったCamera・Light設定を、所有する全モデルへ反映します。
	// @param renderContext Sceneが同じフレームで組み立てた描画準備です。所有しません。
	void UpdateRenderObjects(const Object3dRenderContext& renderContext);
	// @brief Mirror反射Cameraまたは通常Cameraの行列を、所有する全モデルへ反映します。
	// @param camera 次に描画する視点です。Sceneが所有し、このクラスは保持しません。
	void UpdateCameraForDraw(Engine::Camera* camera);
	// Object3d用Pipeline設定後に、Runtimeが所有する全モデルを描画します。
	void Draw() const;
	// Editor変更・移動経路で変わったモデルTransformをColliderへ反映します。
	void SyncColliders();
	// 指定タグの配置物に球Colliderが触れたかを、各配置物が所有する判定で調べます。
	bool IsTouchingTag(const std::string& tag, const SphereCollider& other) const;
	// 指定タグに一致し、モデルがある最初の配置物を借ります。見つからなければnullptrです。
	// 所有権はStageMapRuntimeにあり、配置物の追加・削除・再構築やClearを挟んでポインタを保持しないでください。
	// 戻り値の配置物自体はconstですが、visualが指すモデルまではconstになりません。
	const RuntimeObject* FindByTag(const std::string& tag) const;
	// 指定タグのモデルのTransformだけを借ります。見つからない時はnullptrです。
	// 配置物の削除・再構築やClearを挟んでポインタを保持しないでください。
	const Transform* FindTransformByTag(const std::string& tag) const;
	// 中間地点の状態を名前で指定し、配置・Colliderを変えず見た目だけ切り替えます。
	void SetCheckpointProgress(const std::vector<std::string>& names, int activeIndex);
	// Stage終了時に、実行中のモデルをすべて解放します。
	void Clear();

	// SceneやEditorには一覧の読み取りだけを許し、追加・削除はRebuildとClearに集約します。
	const std::vector<RuntimeObject>& GetObjects() const { return objects_; }

private:
	// 異常系の自動試験だけが、通常は生成できない中間状態を用意します。
	friend class StageMapRuntimeSmokeAccess;
	// JSON/CSVから生成した通常3Dモデルの一覧です。
	std::vector<RuntimeObject> objects_;
};

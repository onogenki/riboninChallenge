#pragma once

#include "Laser.h"
#include "MyMath.h"
#include "StageGimmick.h"
#include <array>
#include <functional>
#include <memory>
#include <string_view>
#include <vector>

namespace Engine { class Camera; }
namespace Engine { class DirectXCommon; }
namespace Engine { class Object3d; }
namespace Engine { class Object3dCommon; }
class Object3dRenderContext;
class LaserRenderer;

// Stage1内を時間で動く4種類の危険Lightを担当するゲームギミックです。
// 鏡による反射はStage1が持つルールなので、ここはコールバックで反射後の線分を受け取ります。
class StageHazardLights : public StageGimmick
{
public:
	using ReflectSegments = std::function<std::vector<LaserSegment>(const std::vector<LaserSegment>&)>;
	// 同じ動きを使うLightの位置を種類別に持ち、描画可能な本数を上限にします。
	static constexpr size_t kMaximumMovingLightsPerType = 4;
	struct MovingLightPositions
	{
		std::vector<Vector3> ceilingSweep;
		std::vector<Vector3> horizontalMove;
		std::vector<Vector3> bottomPulse;
		std::vector<Vector3> orbit;
		// JSONの種類に対応する一覧へ追加し、未登録の種類は変更せずfalseを返します。
		bool Add(const std::string_view& objectType, const Vector3& position);
	};
	// 旧JSONの補完と編集時の変換が同じ種類・名前・位置を使うための定義です。
	struct LegacyLightDefinition { const char* type; const char* name; Vector3 position; };
	static const std::array<LegacyLightDefinition, 4>& GetLegacyLightDefinitions();
	// 旧JSONの初期位置を種類別一覧へ変換し、現在のデータには使用しません。
	static MovingLightPositions MakeLegacyMovingLightPositions();
	// 上限を超える設定は採用せず、見えない光だけが残らないようにします。
	bool SetMovingLightPositions(MovingLightPositions positions);

	// forward宣言したLaserRendererを安全に生成するため、実装はcppに置きます。
	StageHazardLights();
	// forward宣言したLaserRendererを安全に破棄するため、実装はcppに置きます。
	~StageHazardLights() override;
	// 共通更新から既存のライト・反射判定へ渡し、結果を後続ギミックに残します。
	void UpdateGimmick(const StageGimmickContext& context) override;
	void ResetForStage() override { Reset(); }

	// 危険Lightの描画用Rendererを全て準備し、一つでも描けない時は失敗を返します。
	bool Initialize(Engine::DirectXCommon* directXCommon, Engine::Object3dCommon* object3dCommon);
	// Stage切替時に、危険Lightの時間と前Frameの線分を初期状態へ戻します。
	void Reset();
	// Stage JSONから読み込んだ固定Lightを、次の更新から使います。
	void SetStaticLights(std::vector<LaserSegment> lights);
	// 三本の回転Lightの中心を、Stageごとの配置から設定します。
	// 減速が届く範囲を調べるPlayer位置です。Colliderの有効・無効には依存しません。
	void SetSlowPlayerPosition(const Vector3& position) { slowPlayerPosition_ = position; hasSlowPlayerPosition_ = true; }
	void ClearSlowPlayerPosition() { hasSlowPlayerPosition_ = false; }
	void SetOrbitCenter(const Vector3& center);
	const Vector3& GetOrbitCenter() const { return orbitCenter_; }

	// 時刻から危険Lightを更新し、反射・Player接触までを計算します。
	void Update(
		float deltaTime,
		const MyMath::Sphere* playerSphere,
		const ReflectSegments& reflectSegments);
	// 固定鏡がないStageでも、JSONの固定Lightだけを反射・接触判定へ渡します。
	void UpdateStaticOnly(const MyMath::Sphere* playerSphere, const ReflectSegments& reflectSegments, float deltaTime = 0.0f);
	// 更新済みの全危険Lightを、通常CameraまたはMirror反射Cameraへ描画します。
	void Draw(const Engine::Camera& camera, const std::vector<MyMath::OBB>* guideFloors = nullptr) const;
	// 携帯鏡に到達した位置を、各Lightの色でPlayer側へ描きます。
	void DrawMirrorImpacts(const Engine::Camera& camera, const Mirror& mirror, const Vector3& playerPosition, int mirrorSlot) const;
	// 発射位置・描画用Camera・照明を設定し、横Lightモデルを準備します。
	void PrepareSourceModels(const Object3dRenderContext& context, float scale);
	// 通常Cameraと鏡Cameraの双方で、準備済みの発射元モデルを描きます。
	void DrawSourceModels(Engine::Camera& camera) const;
	// 各種類のLightを描画・SpotLight化する時に使う反射後の線分です。
	const std::vector<LaserSegment>& GetCeilingSweepSegments() const { return ceilingSweepSegments_; }
	const std::vector<LaserSegment>& GetHorizontalMoveSegments() const { return horizontalMoveSegments_; }
	const std::vector<LaserSegment>& GetBottomPulseSegments() const { return bottomPulseSegments_; }
	const std::vector<LaserSegment>& GetBottomPulseWarningSegments() const { return bottomPulseWarningSegments_; }
	const std::vector<LaserSegment>& GetOrbitSegments() const { return orbitSegments_; }
	// 動かない直線Lightも反射後の線分を照明と警告に渡します。
	const std::vector<LaserSegment>& GetStaticSegments() const { return staticSegments_; }
	const std::vector<LaserSegment>& GetStaticLightSources() const { return staticLightSources_; }
	// 描画履歴の寿命と接触位置を、ゲーム中の検証から読み取ります。
	const std::vector<LaserSurfaceTrail>& GetSurfaceTrails(size_t lightType) const { return surfaceTrails_.at(lightType); }
	// trueなら現在の危険LightがPlayerへ当たっています。
	bool IsPlayerHit() const { return isPlayerHit_; }
	// Playerとの接触候補を置いた鏡が遮る場合だけ、死亡を防ぎます。
	bool IsPlayerHitThroughPlacedMirrors(const MyMath::Sphere& sphere, const std::vector<const Mirror*>& mirrors) const;
	// 予告線を除く反射後の危険Lightが、指定されたスイッチの球へ届いたか調べます。
	bool IsHitSphere(const MyMath::Sphere& sphere) const;

private:
	// 光種ごとに履歴を所有し、反射後の表面だけを1.2秒間記録します。
	void UpdateSurfaceTrails(float deltaTime);
	std::array<std::vector<LaserSurfaceTrail>, 5> surfaceTrails_{};
	// 各線分の直近の照射位置を持ち、静止中は目印を出さず移動後だけ履歴へ渡します。
	struct SurfaceImpactTrack {
		size_t segmentIndex = 0;
		size_t sourceIndex = 0;
		Vector3 position{};
		Vector3 normal{};
		bool seen = false;
		bool horizontalReflection = false;
	};
	std::array<std::vector<SurfaceImpactTrack>, 5> surfaceImpactTracks_{};
	// PlayerとSwitchに同じ光の太さで接触判定を行います。
	static constexpr float kCollisionPadding = 0.16f;
	// 光源単位で時間を進め、同じ光源の三本は一つの減速状態を共有します。
	struct SourceSlowState {
		float phase = 0.0f;
		float holdRemaining = 0.0f;
		float amount = 0.0f;
		float visualAmount = 0.0f;
		Vector3 sourcePosition{};
		bool hasSourcePosition = false;
	};
	static constexpr float kSlowHoldSeconds = 0.6f;
	static constexpr float kSlowSpeedRate = 0.5f;
	static constexpr float kSlowRecoverySeconds = 0.4f;
	// Playerと光源がこの距離を超えたら、接触中でも減速を解除します。
	static constexpr float kSlowMaxSourceDistance = 25.0f;
	Vector3 slowPlayerPosition_{};
	bool hasSlowPlayerPosition_ = false;
	bool IsSourceWithinSlowRange(const SourceSlowState& state) const;
	// 前フレームの接触状態から各光源の時計を進め、反射後に現在の接触を反映します。
	void AdvanceSourceSlow(SourceSlowState& state, float deltaTime);
	void ApplySourceSlow(std::vector<LaserSegment>& segments, SourceSlowState* states, size_t count, float deltaTime);
	std::array<std::array<SourceSlowState, kMaximumMovingLightsPerType>, 4> movingSlowStates_{};
	std::vector<SourceSlowState> staticSlowStates_;
	// 4種類の危険Lightの現在線分です。
	std::vector<LaserSegment> ceilingSweepSegments_;
	std::vector<LaserSegment> horizontalMoveSegments_;
	std::vector<LaserSegment> bottomPulseSegments_;
	std::vector<LaserSegment> bottomPulseWarningSegments_;
	std::vector<LaserSegment> orbitSegments_;
	std::vector<LaserSegment> staticSegments_;
	std::vector<LaserSegment> staticLightSources_;
	// 同じ時刻なら同じ位置になるよう、移動経過時間だけを保存します。
	float time_ = 0.0f;
	bool isPlayerHit_ = false;

	// 危険Lightの初期位置と移動範囲です。Updateがここを基準に軌道を計算します。
	MovingLightPositions movingLightPositions_ = MakeLegacyMovingLightPositions();
	Vector3 orbitCenter_ = GetLegacyLightDefinitions().back().position;
	// 危険Lightの見た目は、このギミックが所有する専用Rendererへまとめます。
	std::array<std::unique_ptr<Engine::Object3d>, kMaximumMovingLightsPerType> horizontalSourceModels_;
	size_t activeHorizontalSourceModels_ = 0;
	std::unique_ptr<LaserRenderer> ceilingSweepRenderer_;
	std::unique_ptr<LaserRenderer> horizontalMoveRenderer_;
	std::unique_ptr<LaserRenderer> bottomPulseRenderer_;
	std::unique_ptr<LaserRenderer> bottomPulseWarningRenderer_;
	std::unique_ptr<LaserRenderer> orbitRenderer_;
	std::unique_ptr<LaserRenderer> staticRenderer_;
};

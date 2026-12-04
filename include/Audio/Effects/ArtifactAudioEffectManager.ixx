module;
#include <string>
#include <unordered_map>
#include <vector>
export module Artifact.Audio.Effects.Manager;




import Artifact.Audio.Effects.Base;
import Core.ArtifactString;
import Memory.SharedPtr;

export namespace Artifact {

using ArtifactCore::String;

class ArtifactAudioEffectManager {
public:
    // シングルトンインスタンス
    static ArtifactAudioEffectManager& instance();

    // エフェクトファクトリーの登録
    void registerEffectFactory(const String& effectId, AudioEffectFactory factory);
    
    // エフェクトインスタンスの作成
    ArtifactCore::SharedPtr<ArtifactAbstractAudioEffect> createEffect(const String& effectId);
    
    // 登録済みエフェクトの一覧取得
    std::vector<String> getAvailableEffects() const;
    
    // エフェクトの存在確認
    bool hasEffect(const String& effectId) const;

private:
    ArtifactAudioEffectManager() = default;
    ~ArtifactAudioEffectManager() = default;
    
    std::unordered_map<std::string, AudioEffectFactory> effectFactories_;
};

} // namespace Artifact

module;
#include <QObject>
#include <QString>
export module AI.Client;


import Utils.String.UniString;
import Core.AI.CloudAgent;

export namespace Artifact {

using namespace ArtifactCore;

/**
 * @brief AI Client for communication with LLM backends.
 * Refactored to be asynchronous using internal events.
 */
class AIClient : public QObject {
private:
    class Impl;
    Impl* impl_;
public:
    AIClient();
    ~AIClient();

    // singleton
    static AIClient* instance();

    // configuration
    void setApiKey(const UniString& key);
    void setProvider(const UniString& provider);
    // クラウドAIエージェントの設定
    void setCloudAgent(ArtifactCore::ICloudAIAgentPtr agent);
    // クラウドAIのAPIキーを設定
    void setCloudApiKey(const UniString& provider, const UniString& apiKey);

    // 初期化（メニューから明示的に呼び出す）
    bool initialize(const QString& modelPath = QString());
    bool isInitialized() const;
    bool isInitializing() const;
    void shutdown();

    // Send a message to AI synchronously (legacy/wait)
    UniString sendMessage(const UniString& message);

    // Send a message asynchronously
    void postMessage(const UniString& message);

    // Cancel the currently running message generation
    void cancelMessage();

};

}

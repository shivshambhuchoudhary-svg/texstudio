#ifndef AICHATASSISTANT_H
#define AICHATASSISTANT_H

#include "mostQtHeaders.h"
#include "configmanager.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include "chatdelegate.h"
#include "llm/llm_stream.hpp"

class AIChatAssistant : public QWidget
{
    Q_OBJECT
public:
    explicit AIChatAssistant(QWidget *parent = nullptr);
    ~AIChatAssistant() override;

    void setQueryText(const QString &text);
    void clearConversation();
    void executeQuery();

    static QString streamDeltaText(const std::string &eventData);
    static QString errorText(const QJsonObject &answer);
    static QJsonObject messageFromAnthropic(const QJsonArray &content);
    static QJsonArray messagesForAnthropic(const QJsonArray &messages, QString &systemPrompt);
signals:
    void insertText(QString text);
    void executeMacro(QString script);

private slots:
    void slotSend(bool fromToolCall=false);
    void slotInsert();
    void slotAddFavourite();
    void slotManageFavourites();
    void slotCopyText();
    void slotOptions();
    void slotSearch();
    void slotUpdateResults();
    void onRequestCompleted(QNetworkReply *nreply);
    void onTreeViewClicked(const QModelIndex &index);
    void insertTextClicked(const QModelIndex &index);
    void slotShowContextMenu(const QPoint &pos);

protected:
    QTreeView *treeView;
    QToolButton *m_btSend;
    QAction *m_actSend;
    QToolButton *m_btInsert;
    QAction *m_actInsert;
    QToolButton *m_btOptions;
    QAction *m_actOptions;
    QTextEdit *leEntry;
    QLineEdit *m_leSearch;
    QToolButton *m_btSearch;
    QAction *m_actSearch;
    QListView *chatView;
    QStandardItemModel *chatmodel;
    QSplitter *hlBrowser;
    QAction *m_actShow;
    QAction *m_actManageFavourites;
    QMenu *m_newChatMenu;

    QString m_response;
    QString m_stopReason; // reason given by the provider for the end of the answer
    QString m_streamError; // error reported within a stream
    QMap<int,QJsonObject> m_streamToolCalls; // tool calls assembled from streamed deltas (openai format)
    QMap<int,QJsonObject> m_streamBlocks; // content blocks assembled from streamed deltas (anthropic format)
    QString m_conversationFileName;

    QJsonArray ja_messages; // conversation in openai format
    int m_questionStart = 0; // size of the conversation before the current question was added

    QTimer *m_timer = nullptr;
    llm::SseParser m_sse; // carries partial SSE lines/events between reads

    ConfigManager *config;

    QNetworkAccessManager *networkManager;
    QNetworkReply *m_reply = nullptr;
    void writeToFile(QString filename, QString content);
    QString makeJsonDoc() const;
    void updateConversationForChatview();
    void updateStreamedConversation(const QByteArray &data, bool endOfStream);
    void updateInsertToolTip();
    void startConversationFile();
    void stopRequest();
    void discardQuestion();
    void showError(const QString &message);
    void handleAnswer(QJsonObject ja_message);
    static bool isEventStream(const QNetworkReply *reply);
    QJsonArray makeFunctionsJsonArray(bool opanAIFormat=true) const;
    void handleToolCall(QJsonObject jo);
    void collectStreamedData(const std::string &eventData);

    void addMessage (const QString &text, Sender sender);
    void insertTextAtCursor(const QString &text);

    QString tfGetFilename(const QString arg=QString()) const;
    QString tfGetListFiles(const QString arg=QString()) const;
    QString tfGetSelection(const QString arg=QString()) const;
    QString tfRunMacro(const QString arg) const; //TODO ?
    QString tfGetLog(const QString arg=QString()) const; // TODO ? fails only ?
    QString tfGetText(const QString arg=QString()) const;
    QString tfSetCursor(const QString arg) const;
    QString tfSetSelection(const QString arg) const;
    QString tfGetCursorPosition(const QString arg=QString()) const;
    QString tfGetLineText(const QString arg) const;
    QString tfGetLineLength(const QString arg) const;
    QString tfGetNumberLines(const QString arg) const;
    QString tfFindText(const QString arg,bool regExp=false) const;
    QString tfReplaceSelectedText(const QString arg) const;

    QMap<QString,int> retrieveToolArguments(const QString &parameter) const;
    QMap<QString,QString> retrieveToolArgumentsString(const QString &parameter) const;

    struct ToolFunction
    {
        QString name;
        QString description;
        QString parameter;
        std::function<QString(const QString)> func;
    };
    QList<ToolFunction> m_toolFunctions;
    /*!
     * \brief register functions as tools for AI provider
     */
    void registerToolFunctions();

    // handle favourite queries
    struct FavouriteQuery
    {
        QString title;
        QString query;
    };
    QList<FavouriteQuery> m_favouriteQueries;

    void loadFavourites();
    void storeFavourites();
    void updateFavouriteMenu();
};

#endif // AICHATASSISTANT_H

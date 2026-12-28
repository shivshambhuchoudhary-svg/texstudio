#include "aichatassistant.h"
#include <QNetworkReply>
#include <QNetworkProxyFactory>
#include <QJsonDocument>
#include <QJsonArray>
#include "aiquerystoragemodel.h"
#include <QShortcut>
#include "texstudio.h"
#include "qdocumentsearch.h"

extern Texstudio *txsInstance;

/// key for the original content blocks of an anthropic answer. It is only present while tool calls are processed
static const QString anthropicContentKey="anthropic_content";

AIChatAssistant::AIChatAssistant(QWidget *parent)
    : QWidget{parent}
{
    config=dynamic_cast<ConfigManager *>(ConfigManagerInterface::getInstance());

    m_btSearch=new QToolButton();
    m_actSearch=new QAction();
    m_actSearch->setIcon(getRealIcon("edit-find"));
    m_actSearch->setToolTip(tr("Search in previous conversations"));
    connect(m_actSearch,&QAction::triggered,this,&AIChatAssistant::slotSearch);
    m_btSearch->setDefaultAction(m_actSearch);
    m_leSearch=new QLineEdit();
    m_leSearch->setPlaceholderText(tr("Search in conversations"));
    auto *hlayoutSearch=new QHBoxLayout();
    hlayoutSearch->addWidget(m_leSearch);
    hlayoutSearch->addWidget(m_btSearch);

    AIQueryStorageModel *model=new AIQueryStorageModel(this);
    QString path=config->configBaseDir;
    if(!path.endsWith(QDir::separator())) path+=QDir::separator();
    path+=QString("ai_conversation");
    model->setStoragePath(path);
    treeView=new QTreeView();
    treeView->setModel(model);
    connect(treeView, &QTreeView::clicked, this, &AIChatAssistant::onTreeViewClicked);

    auto *vtreeLayout=new QVBoxLayout();
    vtreeLayout->addLayout(hlayoutSearch);
    vtreeLayout->addWidget(treeView);
    QWidget *wdgtTree=new QWidget();
    wdgtTree->setLayout(vtreeLayout);

    chatView = new QListView(this);
    chatmodel = new QStandardItemModel(this);

    ChatDelegate *delegate = new ChatDelegate();
    connect(delegate,&ChatDelegate::insertTextClicked,this,&AIChatAssistant::insertTextClicked);
    chatView->setItemDelegate(delegate);
    chatView->setModel(chatmodel);
    chatView->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    chatView->setSelectionMode(QAbstractItemView::NoSelection);
    chatView->setSpacing(2);
    chatView->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    chatView->setContextMenuPolicy(Qt::CustomContextMenu);
    QShortcut *shortcutInsert = new QShortcut(QKeySequence::Copy, chatView);
    connect(shortcutInsert,&QShortcut::activated,this,&AIChatAssistant::slotCopyText);
    connect(chatView,&QListView::customContextMenuRequested,this,&AIChatAssistant::slotShowContextMenu);

    hlBrowser=new QSplitter();
    hlBrowser->addWidget(wdgtTree);
    hlBrowser->addWidget(chatView);

    wdgtTree->hide();

    // Set the stretch factors (30:70 ratio)
    int ratio=qRound(config->ai_splitter*100);
    hlBrowser->setStretchFactor(0, ratio);  // 30% for wdgtTree
    hlBrowser->setStretchFactor(1, 100-ratio);  // 70% for chatView

    leEntry=new QTextEdit();
    leEntry->setPlaceholderText(tr("Enter your query here"));
    QAction *actAccept=new QAction(leEntry);
    connect(actAccept, &QAction::triggered,this,&AIChatAssistant::slotSend);
    actAccept->setShortcut(QKeySequence(Qt::CTRL + Qt::Key_Return));
    leEntry->addAction(actAccept);
    m_actSend=new QAction();
    m_actSend->setIcon(getRealIcon("document-send"));
    m_actSend->setToolTip(tr("Send Query to AI provider (ctrl+enter)"));
    connect(m_actSend,&QAction::triggered,this,&AIChatAssistant::slotSend);
    m_btSend=new QToolButton();
    m_btSend->setDefaultAction(m_actSend);

    m_actInsert=new QAction();
    m_actInsert->setIcon(getRealIcon("download"));
    m_actInsert->setToolTip(tr("Insert response"));
    connect(m_actInsert,&QAction::triggered,this,&AIChatAssistant::slotInsert);
    m_btInsert=new QToolButton();
    m_btInsert->setDefaultAction(m_actInsert);
    auto *actFavorite=new QAction(this);
    actFavorite->setIcon(getRealIcon("bookmark-new"));
    actFavorite->setToolTip(tr("Add favourite query"));
    connect(actFavorite,&QAction::triggered,this,&AIChatAssistant::slotAddFavourite);
    auto *btFavorite=new QToolButton();
    btFavorite->setDefaultAction(actFavorite);
    m_actOptions=new QAction();
    m_actOptions->setIcon(getRealIcon("configure"));
    m_actOptions->setToolTip(tr("Options"));
    connect(m_actOptions,&QAction::triggered,this,&AIChatAssistant::slotOptions);
    m_btOptions=new QToolButton();
    m_btOptions->setDefaultAction(m_actOptions);

    auto *hlayout=new QHBoxLayout();
    hlayout->addWidget(leEntry);
    auto *vl=new QVBoxLayout();
    vl->addWidget(m_btSend,0,Qt::AlignTop);
    vl->addWidget(m_btInsert,0,Qt::AlignTop);
    vl->addWidget(btFavorite,0,Qt::AlignTop);
    auto *vspacer=new QSpacerItem(20,40,QSizePolicy::Minimum,QSizePolicy::Expanding);
    vl->addSpacerItem(vspacer);
    vl->addWidget(m_btOptions,0,Qt::AlignBottom);
    hlayout->addLayout(vl);
    auto *wdgt=new QWidget();
    wdgt->setLayout(hlayout);

    m_newChatMenu=new QMenu();
    m_actShow=new QAction(tr("&Show/Hide previous conversations"));
    connect(m_actShow,&QAction::triggered,[=](){
        wdgtTree->setVisible(!wdgtTree->isVisible());
    });
    m_newChatMenu->addAction(m_actShow);
    m_actManageFavourites=new QAction(tr("Manage favourites"),this);
    connect(m_actManageFavourites,&QAction::triggered,this,&AIChatAssistant::slotManageFavourites);
    m_newChatMenu->addAction(m_actManageFavourites);
    m_newChatMenu->addSeparator();

    auto *actNewChat=new QAction(this);
    actNewChat->setIcon(getRealIcon("document-new"));
    actNewChat->setToolTip(tr("Start a new conversation"));
    connect(actNewChat,&QAction::triggered,this,&AIChatAssistant::clearConversation);
    auto *btNewChat=new QToolButton();
    btNewChat->setDefaultAction(actNewChat);
    btNewChat->setPopupMode(QToolButton::MenuButtonPopup);
    btNewChat->setMenu(m_newChatMenu);
    auto *topLayout=new QHBoxLayout();
    topLayout->setContentsMargins(0,0,0,3);
    topLayout->addWidget(btNewChat,0,Qt::AlignLeft);
    topLayout->addStretch();
    auto *topWidget=new QWidget();
    topWidget->setLayout(topLayout);

    auto *splt=new QSplitter();
    splt->setOrientation(Qt::Vertical);
    splt->addWidget(hlBrowser);
    splt->addWidget(wdgt);

    auto *ly=new QVBoxLayout();
    ly->setSpacing(0);
    ly->addWidget(topWidget);
    ly->addWidget(splt);
    setLayout(ly);
    setWindowTitle(tr("AI chat assistant"));
    setFocusProxy(leEntry);
    leEntry->setFocus();

    resize(config->ai_width,config->ai_height);

    networkManager = new QNetworkAccessManager();

    // register AI tool functions
    registerToolFunctions();

    // load favourites
    loadFavourites();
}

AIChatAssistant::~AIChatAssistant()
{
    // store favourites
    storeFavourites();

    config->ai_width=width();
    config->ai_height=height();
    QList<int> sizes=hlBrowser->sizes();
    config->ai_splitter=sizes[0]/(double)(sizes[0]+sizes[1]);
    if (networkManager) {
        networkManager->deleteLater();
        networkManager=nullptr;
    }
    delete m_newChatMenu;
}
/*!
 * \brief preset query text
 * This comes typically from a macro
 * \param text
 */
void AIChatAssistant::setQueryText(const QString &text)
{
    leEntry->setText(text);
}
/*!
 * \brief start a new conversation
 */
void AIChatAssistant::clearConversation()
{
    stopRequest();
    ja_messages=QJsonArray();
    startConversationFile();
    // clear result widget
    chatmodel->clear();
    // clear textedit
    leEntry->clear();
}
/*!
 * \brief choose a new file for storing the conversation and add it to the list of conversations
 */
void AIChatAssistant::startConversationFile()
{
    const QString fileName=QDateTime::currentDateTime().toString("yyyyMMddHHmmss")+"_conversation.json";
    m_conversationFileName=config->configBaseDir+"/ai_conversation/"+fileName;
    // append new filename to list of conversations
    AIQueryStorageModel *model=dynamic_cast<AIQueryStorageModel *>(treeView->model());
    model->addFileName(fileName);
}
/*!
 * \brief execute query from outer level
 * This is used when macros are involved
 */
void AIChatAssistant::executeQuery()
{
    slotSend();
}
/*!
 * \brief send question to ai provider
 */
void AIChatAssistant::slotSend(bool fromToolCall)
{
    if(config->ai_provider==0){
        //disabled
        updateConversationForChatview();
        addMessage(tr("AI chat disabled. Please select an AI provider in the settings."),Sender::Error);
        return;
    }
    if(m_reply){
        // if reply is active, stop it
        stopRequest();
        return;
    }
    QString question=leEntry->toPlainText();
    if(question.isEmpty() && !fromToolCall){
        return;
    }
    if(!networkManager){
        networkManager = new QNetworkAccessManager();
        if(!networkManager) return;
    }
    // clear previous response
    m_response.clear();
    m_streamToolCalls.clear();
    m_streamBlocks.clear();
    m_streamError.clear();
    m_stopReason.clear();
    if(!fromToolCall){
        m_questionStart=ja_messages.size();
    }
    if(m_conversationFileName.isEmpty() && config->ai_recordConversation){
        // dock is used without explicitly starting a new conversation
        startConversationFile();
    }

    QString url;
    switch(config->ai_provider){
        case 1: url="https://api.mistral.ai/v1/chat/completions";
            break;
        case 2: url="https://api.openai.com/v1/chat/completions";
            break;
        case 3: url=config->ai_apiurl;
            break;
        case 4: url="https://api.anthropic.com/v1/messages";
            break;
        case 5: url="https://openrouter.ai/api/v1/chat/completions";
            break;
        default:
            url="https://api.mistral.ai/v1/chat/completions";
    }

    const bool anthropicFormat=url.endsWith("/v1/messages");

    QJsonObject dd;
    dd["model"]=config->ai_preferredModel;

    if(anthropicFormat){
        // anthropic compatible API, max_tokens is required
        dd["max_tokens"]=config->ai_maxTokens;
    }

    if(config->ai_provider==1){
        // check if temperature is valid
        bool ok;
        float t=config->ai_temperature.toFloat(&ok);
        if(ok && t>0 && t<=2){
            dd["temperature"]=config->ai_temperature;
        }
    }
    if(config->ai_provider==2){
        // work-around for openai
        bool ok;
        float val=config->ai_temperature.toFloat(&ok);
        if(ok && val>=0 && val<=2){
            dd["temperature"]=val;
        }
    }
    if(config->ai_streamResults){
        dd["stream"] = true;
        m_sse.reset();
        m_timer=new QTimer(this);
        m_timer->setInterval(100);
        connect(m_timer,&QTimer::timeout,this,&AIChatAssistant::slotUpdateResults);
    }
    if(config->ai_useFunctions){
        // advertise available tool calls
        QJsonArray ja_functions=makeFunctionsJsonArray(!anthropicFormat);
        dd["tools"]=ja_functions;
    }
    if(ja_messages.isEmpty() and !config->ai_systemPrompt.isEmpty()){
        // add system prompt as first message of the conversation
        QJsonObject ja_message;
        ja_message["role"]="system";
        QString msg=config->ai_systemPrompt;
        msg.replace("%txsSelectedText%",tfGetSelection());
        ja_message["content"]=msg;
        ja_messages.append(ja_message);
    }
    if(!fromToolCall){
        // add message from user to conversation
        // skip when called from tool call
        QJsonObject ja_message;
        ja_message["role"]="user";
        // prepend selected text to question
        ja_message["content"]=question;

        // for now single questions only
        //ja_messages=QJsonArray();
        ja_messages.append(ja_message);
    }
    updateConversationForChatview();

    if(anthropicFormat){
        QString systemPrompt;
        dd["messages"]=messagesForAnthropic(ja_messages,systemPrompt);
        if(!systemPrompt.isEmpty()){
            dd["system"]=systemPrompt;
        }
    }else{
        dd["messages"]=ja_messages;
    }

    QJsonDocument jsonDoc(dd);
    QString data=jsonDoc.toJson();
    if(anthropicFormat){
        // anthropic compatible API
        QNetworkRequest request = QNetworkRequest(QUrl(url));
        request.setRawHeader("User-Agent", "TeXstudio Chat Assistant");
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        request.setRawHeader("Accept", "application/json");
        request.setRawHeader("x-api-key", QString("%1").arg(config->ai_apikey).toUtf8());
        request.setRawHeader("anthropic-version", "2023-06-01");
        m_reply = networkManager->post(request,data.toUtf8());
    }else{
        // openAI compatible API
        QNetworkRequest request = QNetworkRequest(QUrl(url));
        request.setRawHeader("User-Agent", "TeXstudio Chat Assistant");
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        request.setRawHeader("Accept", "application/json");
        request.setRawHeader("Authorization", QString("Bearer %1").arg(config->ai_apikey).toUtf8());
        m_reply = networkManager->post(request,data.toUtf8());
    }
    // connect to the reply, not to the network manager which lives longer than a single request. Errors are signaled by finished as well.
    connect(m_reply, &QNetworkReply::finished, this, [this,reply=m_reply](){
        onRequestCompleted(reply);
    });
    // use btSend as stop button
    m_actSend->setToolTip(tr("Stop current query !"));
    m_actSend->setIcon(getRealIcon("stop"));
    if(m_timer){
        m_timer->start();
    }
}
/*!
 * \brief stop the current request if there is any
 */
void AIChatAssistant::stopRequest()
{
    if(m_reply){
        m_reply->abort(); // emits finished, i.e. onRequestCompleted cleans up
    }
}
/*!
 * \brief insert response
 * Cut response to meanigful part and insert it to the editor
 */
void AIChatAssistant::slotInsert()
{
    if(m_response.isEmpty()) return;
    insertTextAtCursor(m_response);
}
/*!
 * \brief add current query as "favourite" for easy reuse
 */
void AIChatAssistant::slotAddFavourite()
{
    QString question=leEntry->toPlainText();
    if(question.isEmpty()){
        return;
    }
    // ask for a name for the favourite
    bool ok;
    QString name = QInputDialog::getText(this, tr("Add favourite query"),
                                         tr("Name for favourite query:"), QLineEdit::Normal,
                                         question.left(20), &ok);
    if (ok && !name.isEmpty()) {
        FavouriteQuery fq;
        fq.title=name;
        fq.query=question;
        m_favouriteQueries.append(fq);
        updateFavouriteMenu();
    }
}

void AIChatAssistant::slotManageFavourites()
{
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Manage favourites"));

    auto *table=new QTableWidget(&dlg);
    table->setColumnCount(1);
    table->setHorizontalHeaderLabels({tr("Title")});
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAlternatingRowColors(true);
    table->horizontalHeader()->setStretchLastSection(true);

    auto *queryEdit=new QTextEdit(&dlg);
    queryEdit->setPlaceholderText(tr("Query"));
    queryEdit->setEnabled(false);

    QList<QString> queries;
    queries.reserve(m_favouriteQueries.size());

    table->setRowCount(m_favouriteQueries.size());
    for(int row=0;row<m_favouriteQueries.size();++row){
        table->setItem(row,0,new QTableWidgetItem(m_favouriteQueries.at(row).title));
        queries.append(m_favouriteQueries.at(row).query);
    }

    auto *moveUp=new QPushButton(tr("Move up"),&dlg);
    auto *moveDown=new QPushButton(tr("Move down"),&dlg);
    auto *remove=new QPushButton(tr("Remove"),&dlg);
    auto *controls=new QHBoxLayout();
    controls->addWidget(moveUp);
    controls->addWidget(moveDown);
    controls->addWidget(remove);
    controls->addStretch();

    auto moveRow=[table,&queries](int offset){
        const int row=table->currentRow();
        const int target=row+offset;
        if(row<0 || target<0 || target>=table->rowCount()){
            return;
        }
        queries.swapItemsAt(row,target);
        QTableWidgetItem *item=table->takeItem(row,0);
        table->setItem(row,0,table->takeItem(target,0));
        table->setItem(target,0,item);
        table->selectRow(target);
    };
    connect(moveUp,&QPushButton::clicked,[moveRow](){ moveRow(-1); });
    connect(moveDown,&QPushButton::clicked,[moveRow](){ moveRow(1); });
    connect(remove,&QPushButton::clicked,[table,&queries,queryEdit](){
        const int row=table->currentRow();
        if(row>=0){
            queries.removeAt(row);
            table->removeRow(row);
            if(table->rowCount()==0){
                queryEdit->clear();
                queryEdit->setEnabled(false);
            }
        }
    });

    connect(table,&QTableWidget::currentCellChanged,
            [table,queryEdit,&queries](int currentRow,int, int, int){
        if(currentRow<0 || currentRow>=queries.size()){
            queryEdit->clear();
            queryEdit->setEnabled(false);
            return;
        }
        QSignalBlocker blocker(queryEdit);
        queryEdit->setEnabled(true);
        queryEdit->setPlainText(queries.at(currentRow));
    });
    connect(queryEdit,&QTextEdit::textChanged,[table,queryEdit,&queries](){
        const int row=table->currentRow();
        if(row>=0 && row<queries.size()){
            queries[row]=queryEdit->toPlainText();
        }
    });

    auto *buttonBox=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dlg);
    connect(buttonBox,&QDialogButtonBox::accepted,[this,&dlg,table,&queries](){
        QList<FavouriteQuery> favourites;
        for(int row=0;row<table->rowCount();++row){
            const QString title=table->item(row,0)->text().trimmed();
            const QString query=queries.at(row);
            if(title.isEmpty() || query.isEmpty()){
                QMessageBox::warning(&dlg,tr("Invalid favourite"),
                                     tr("Favourite titles and queries must not be empty."));
                return;
            }
            favourites.append({title,query});
        }
        m_favouriteQueries=favourites;
        updateFavouriteMenu();
        dlg.accept();
    });
    connect(buttonBox,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);

    auto *splitter=new QSplitter(Qt::Horizontal,&dlg);
    splitter->addWidget(table);
    splitter->addWidget(queryEdit);
    splitter->setStretchFactor(0,1);
    splitter->setStretchFactor(1,2);

    auto *layout=new QVBoxLayout(&dlg);
    layout->addWidget(splitter);
    layout->addLayout(controls);
    layout->addWidget(buttonBox);
    dlg.resize(600,350);
    if(table->rowCount()>0){
        table->selectRow(0);
    }
    dlg.exec();
}

void AIChatAssistant::slotCopyText()
{
    // find index with selection
    QModelIndex index;
    for(int row=0;row<chatmodel->rowCount();++row){
        QModelIndex idx=chatmodel->index(row,0);
        if(idx.data(Qt::UserRole+1).toInt()>-1 && idx.data(Qt::UserRole+2).toInt()>-1){
            index=idx;
            break;
        }
    }
    if(index.isValid()){
        const QString text=index.data(Qt::DisplayRole).toString();
        int pos1=index.data(Qt::UserRole+1).toInt();
        int pos2=index.data(Qt::UserRole+2).toInt();
        if(pos1>-1 && pos2>0){
            QTextDocument doc;
            doc.setMarkdown(text);
            QTextCursor cursor(&doc);
            cursor.setPosition(pos1);
            cursor.setPosition(pos2,QTextCursor::KeepAnchor);
            QApplication::clipboard()->setText(cursor.selectedText());
        }
    }
}
/*!
 * \brief show a dialog
 * Ask for textedit with systemprompt
 * Slider with temperature
 */
void AIChatAssistant::slotOptions()
{
    QDialog dlg;
    auto *ly=new QVBoxLayout();
    auto *leSystemPrompt=new QTextEdit();
    if(!ja_messages.isEmpty()){
        leSystemPrompt->setEnabled(false);
        if(ja_messages.first()["role"]=="system")
            leSystemPrompt->setText(ja_messages.first()["content"].toString());
        leSystemPrompt->setToolTip(tr("System prompt can't be altered mid-conversation"));
    }else{
        leSystemPrompt->setText(config->ai_systemPrompt);
        if(config->ai_systemPrompt.isEmpty()){
            leSystemPrompt->setPlaceholderText(tr("System prompt"));
        }
    }
    ly->addWidget(leSystemPrompt);
    auto *leTemp=new QLineEdit();
    leTemp->setText(config->ai_temperature);
    // use validator which allow 0.0 to 1.0/2.0
    float maxTemp=1.0;
    QRegularExpression rx("0\\.[0-9]*|1");
    if(config->ai_provider==2){
        maxTemp=2.0;
        rx.setPattern("[01]\\.[0-9]*|2");
    }
    if(config->ai_provider==3){
        leTemp->setEnabled(false);
        leTemp->setText(tr("-"));
        leTemp->setToolTip(tr("Temperature not supported for local models"));
    }else{
        auto *validator=new QRegularExpressionValidator(rx);
        leTemp->setValidator(validator);
        leTemp->setToolTip(tr("Values between 0 and %1").arg(maxTemp));
    }
    // add label in front of slider
    auto *lblTemp=new QLabel(tr("Temperature"));
    auto *hl=new QHBoxLayout();
    hl->addWidget(lblTemp);
    hl->addWidget(leTemp);
    ly->addLayout(hl);
    auto *cbStream=new QCheckBox(tr("Stream results"));
    cbStream->setChecked(config->ai_streamResults);
    ly->addWidget(cbStream);

    auto *buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok
                                     | QDialogButtonBox::Cancel);

    connect(buttonBox, &QDialogButtonBox::accepted,[&](){
        if(ja_messages.isEmpty())
            config->ai_systemPrompt=leSystemPrompt->toPlainText();
        if(config->ai_provider!=3)
            config->ai_temperature=leTemp->text();
        config->ai_streamResults=cbStream->isChecked();
        dlg.close();
    });
    connect(buttonBox, &QDialogButtonBox::rejected, [&](){
        dlg.close();
    });
    ly->addWidget(buttonBox);
    dlg.setLayout(ly);
    dlg.exec();
}
/*!
 * \brief filter old conversations
 */
void AIChatAssistant::slotSearch()
{
    QString text=m_leSearch->text();
    AIQueryStorageModel *model=dynamic_cast<AIQueryStorageModel *>(treeView->model());
    model->setFilter(text);
}
/*!
 * \brief read stream results from ai provider
 */
void AIChatAssistant::slotUpdateResults()
{
    // leave everything which is not a stream (errors, servers which don't support streaming) to onRequestCompleted
    if (!m_reply || m_reply->error() != QNetworkReply::NoError || !isEventStream(m_reply)) return;
    QByteArray data=m_reply->readAll();
    if(!data.isEmpty()){
        updateStreamedConversation(data,false);
    }
}
/*!
 * \brief check if reply is a stream of server sent events
 */
bool AIChatAssistant::isEventStream(const QNetworkReply *reply)
{
    return reply->header(QNetworkRequest::ContentTypeHeader).toString().startsWith("text/event-stream");
}
/*!
 * \brief extract the error message from the answer of an ai provider
 * \return empty string if it does not contain an error
 */
QString AIChatAssistant::errorText(const QJsonObject &answer)
{
    const QJsonValue error=answer["error"];
    if(error.isString()) return error.toString();
    if(error.isObject()){
        const QString message=error.toObject()["message"].toString();
        return message.isEmpty() ? QString::fromUtf8(QJsonDocument(error.toObject()).toJson(QJsonDocument::Compact)) : message;
    }
    if(answer["message"].isString()) return answer["message"].toString();
    if(answer["detail"].isString()) return answer["detail"].toString();
    if(answer["detail"].isArray()) return QString::fromUtf8(QJsonDocument(answer["detail"].toArray()).toJson(QJsonDocument::Compact));
    return QString();
}
/*!
 * \brief remove unanswered question from conversation, so that it is not sent again with the next question
 */
void AIChatAssistant::discardQuestion()
{
    while(ja_messages.size()>m_questionStart){
        ja_messages.removeLast();
    }
}
/*!
 * \brief present error in chat view and discard the question
 * The question is still present in the entry widget and can be sent again.
 */
void AIChatAssistant::showError(const QString &message)
{
    discardQuestion();
    addMessage(tr("Error: %1").arg(message),Sender::Error);
}
/*!
 * \brief handle received data from AI provider
 * Called once for each request, no matter if it was successful, failed or was stopped
 */
void AIChatAssistant::onRequestCompleted(QNetworkReply *nreply)
{
    if(m_timer){
        m_timer->stop();
        delete m_timer;
        m_timer=nullptr;
    }
    nreply->deleteLater();
    m_reply=nullptr;
    m_actSend->setToolTip(tr("Send Query to AI provider"));
    m_actSend->setIcon(getRealIcon("document-send"));

    if(nreply->error()==QNetworkReply::OperationCanceledError){
        // stopped by user
        discardQuestion();
        return;
    }
    const QByteArray data=nreply->readAll();
    if(nreply->error()!=QNetworkReply::NoError){
        // the server usually explains what is wrong, e.g. unknown model
        const QString message=errorText(QJsonDocument::fromJson(data).object());
        showError(message.isEmpty() ? nreply->errorString() : message);
        return;
    }

    QJsonObject ja_message;
    if(isEventStream(nreply)){
        // data may be empty as slotUpdateResults has already read everything, still the stream needs to be finished
        updateStreamedConversation(data,true);
        if(!m_streamError.isEmpty()){
            showError(m_streamError);
            return;
        }
        if(m_streamBlocks.isEmpty()){
            ja_message["content"]=m_response;
            QJsonArray ja_toolCalls;
            for(const QJsonObject &tc:std::as_const(m_streamToolCalls)){
                ja_toolCalls.append(tc);
            }
            if(!ja_toolCalls.isEmpty()){
                ja_message["tool_calls"]=ja_toolCalls;
            }
        }else{
            QJsonArray ja_content;
            for(QJsonObject block:std::as_const(m_streamBlocks)){
                if(block["type"].toString()=="tool_use"){
                    // arguments are streamed as text
                    block["input"]=QJsonDocument::fromJson(block["input"].toString().toUtf8()).object();
                }
                ja_content.append(block);
            }
            ja_message=messageFromAnthropic(ja_content);
        }
    }else{
        const QJsonObject obj=QJsonDocument::fromJson(data).object();
        const QJsonArray arr=obj["choices"].toArray();
        if(arr.size()>0){
            const QJsonObject ja_choice=arr[0].toObject();
            ja_message=ja_choice["message"].toObject();
            m_stopReason=ja_choice["finish_reason"].toString();
        }else if(obj["type"].toString()=="message"){
            // anthropic api format
            ja_message=messageFromAnthropic(obj["content"].toArray());
            m_stopReason=obj["stop_reason"].toString();
        }else{
            const QString message=errorText(obj);
            showError(message.isEmpty() ? tr("The answer of the AI provider is not understood.") : message);
            return;
        }
    }
    handleAnswer(ja_message);
}
/*!
 * \brief handle complete answer
 * Either run the requested tools or add the answer to the conversation
 * \param ja_message message in openai format
 */
void AIChatAssistant::handleAnswer(QJsonObject ja_message)
{
    const bool isCutOff=m_stopReason=="length" || m_stopReason=="max_tokens";
    if(!ja_message["tool_calls"].toArray().isEmpty() && config->ai_useFunctions && !isCutOff && m_stopReason!="refusal"){
        // tool call, handle instead of inserting
        // completely ignored when disabled. Arguments may be incomplete if the answer is cut off.
        handleToolCall(ja_message);
        return;
    }
    ja_message.remove("tool_calls"); // the provider would expect a result for each of them
    ja_message.remove(anthropicContentKey);
    ja_message["role"]="assistant";
    m_response=ja_message["content"].toString();
    if(m_response.isEmpty()){
        showError(m_stopReason.isEmpty() ? tr("The answer is empty.") : tr("The answer is empty (%1).").arg(m_stopReason));
        return;
    }
    // original content is only needed as long as the answer is in progress
    for(int i=m_questionStart;i<ja_messages.size();++i){
        QJsonObject obj=ja_messages[i].toObject();
        if(obj.contains(anthropicContentKey)){
            obj.remove(anthropicContentKey);
            ja_messages[i]=obj;
        }
    }
    ja_messages.append(ja_message); // update conversation
    updateConversationForChatview();
    if(isCutOff){
        addMessage(tr("The answer is incomplete, the maximum number of tokens was reached."),Sender::Error);
    }
    updateInsertToolTip();
    // update record of conversation
    if(config->ai_recordConversation){
        QString conv=makeJsonDoc();
        writeToFile(m_conversationFileName,conv);
    }
}
/*!
 * \brief adapt tooltip of insert action to the last response
 */
void AIChatAssistant::updateInsertToolTip()
{
    // check if macro, then execute instead of insert
    if(m_response.contains("```javascript")||m_response.contains("```bash")){ // mistral ai sometimes declares txs macros as bash
        m_actInsert->setToolTip(tr("Execute as macro"));
    }else{
        if(m_response.contains("```latex")){
            m_actInsert->setToolTip(tr("Insert code into text"));
        }else{
            m_actInsert->setToolTip(tr("Insert into text"));
        }
    }
}
/*!
 * \brief convert content blocks of an anthropic answer into a message in openai format
 * An answer may start with (empty) thinking blocks and contain several texts and tool calls.
 */
QJsonObject AIChatAssistant::messageFromAnthropic(const QJsonArray &content)
{
    QString text;
    QJsonArray ja_toolCalls;
    for(const QJsonValue &v:content){
        const QJsonObject block=v.toObject();
        const QString type=block["type"].toString();
        if(type=="text"){
            text+=block["text"].toString();
        }else if(type=="tool_use"){
            const QString arguments=QString::fromUtf8(QJsonDocument(block["input"].toObject()).toJson(QJsonDocument::Compact));
            ja_toolCalls.append(QJsonObject{
                {"id",block["id"]},
                {"type","function"},
                {"function",QJsonObject{{"name",block["name"]},{"arguments",arguments}}}
            });
        }
    }
    QJsonObject ja_message{{"role","assistant"},{"content",text}};
    if(!ja_toolCalls.isEmpty()){
        ja_message["tool_calls"]=ja_toolCalls;
        ja_message[anthropicContentKey]=content;
    }
    return ja_message;
}
/*!
 * \brief convert conversation from openai to anthropic format
 * Tool calls and their results are content blocks of assistant/user messages. All results of an answer need to be in a single message.
 * \param messages
 * \param systemPrompt is not part of the messages, so it is returned separately
 */
QJsonArray AIChatAssistant::messagesForAnthropic(const QJsonArray &messages, QString &systemPrompt)
{
    QJsonArray result;
    QJsonArray ja_toolResults;
    const auto addToolResults=[&](){
        if(ja_toolResults.isEmpty()) return;
        result.append(QJsonObject{{"role","user"},{"content",ja_toolResults}});
        ja_toolResults=QJsonArray();
    };
    for(const QJsonValue &v:messages){
        const QJsonObject message=v.toObject();
        const QString role=message["role"].toString();
        const QString text=message["content"].toString();
        if(role=="tool"){
            ja_toolResults.append(QJsonObject{
                {"type","tool_result"},
                {"tool_use_id",message["tool_call_id"]},
                {"content",text}
            });
            continue;
        }
        addToolResults();
        if(role=="system"){
            systemPrompt=text;
            continue;
        }
        const QJsonArray ja_toolCalls=message["tool_calls"].toArray();
        if(message.contains(anthropicContentKey)){
            // thinking needs to be sent back unchanged while tool calls are processed
            result.append(QJsonObject{{"role",role},{"content",message[anthropicContentKey]}});
        }else if(!ja_toolCalls.isEmpty()){
            QJsonArray ja_content;
            if(!text.isEmpty()){
                ja_content.append(QJsonObject{{"type","text"},{"text",text}});
            }
            for(const QJsonValue &call:ja_toolCalls){
                const QJsonObject function=call.toObject()["function"].toObject();
                ja_content.append(QJsonObject{
                    {"type","tool_use"},
                    {"id",call.toObject()["id"]},
                    {"name",function["name"]},
                    {"input",QJsonDocument::fromJson(function["arguments"].toString().toUtf8()).object()}
                });
            }
            result.append(QJsonObject{{"role",role},{"content",ja_content}});
        }else if(!text.isEmpty()){
            result.append(QJsonObject{{"role",role},{"content",text}});
        }
    }
    addToolResults();
    return result;
}
/*!
 * \brief show query and results of recorded conversation
 * \param index
 */
void AIChatAssistant::onTreeViewClicked(const QModelIndex &index)
{
    stopRequest();
    AIQueryStorageModel *model=dynamic_cast<AIQueryStorageModel *>(treeView->model());
    QString filename=model->getFileName(index);
    QFile file(filename);
    if(file.open(QIODevice::ReadOnly)){
        QByteArray data=file.readAll();
        QJsonDocument doc=QJsonDocument::fromJson(data);
        QJsonObject obj=doc.object();
        ja_messages=obj["messages"].toArray();
        updateConversationForChatview();
        // prepare last response
        QJsonObject ja_message=ja_messages.last().toObject();
        m_response=ja_message["content"].toString();
        updateInsertToolTip();
    }else{
        // no query sent yet
        ja_messages=QJsonArray();
        chatmodel->clear();
    }
}
/*! \brief insert text from response to editor
 * This is used when clicking the "Insert" button in the chat view
 * \param index
 */
void AIChatAssistant::insertTextClicked(const QModelIndex &index)
{
    QString text=index.data(Qt::DisplayRole).toString();
    insertTextAtCursor(text);
}
/*!
 * \brief show context menu in chat view, e.g. for copying parts of the response
 * \param pos
 */
void AIChatAssistant::slotShowContextMenu(const QPoint &pos)
{
    QModelIndex index=chatView->indexAt(pos);
    if(index.isValid()){
        QMenu menu;
        QAction *actCopy=new QAction(tr("&Copy"),&menu);
        connect(actCopy,&QAction::triggered,this,&AIChatAssistant::slotCopyText);
        menu.addAction(actCopy);
        menu.exec(chatView->viewport()->mapToGlobal(pos));
    }
}
/*!
 * \brief write content to file
 * \param filename
 * \param content
 */
void AIChatAssistant::writeToFile(QString filename, QString content)
{
    QFileInfo fi(filename);
    QDir dir=fi.dir();
    if(!dir.exists()){
        dir.mkpath(fi.absolutePath());
    }

    QFile file(filename);
    if (file.open(QIODevice::WriteOnly)) {
        QTextStream stream(&file);
        stream << content;
        file.close();
    }
}
/*!
 * \brief construct json document
 * \return
 */
QString AIChatAssistant::makeJsonDoc() const
{
    QJsonObject dd;
    dd["model"]=config->ai_preferredModel;
    if(!config->ai_systemPrompt.isEmpty()){
        // add system prompt to query
        QJsonObject ja_message;
        ja_message["role"]="system";
        ja_message["content"]=config->ai_systemPrompt;
    }
    //ja_messages is updated externally
    dd["messages"]=ja_messages;

    QJsonDocument jsonDoc(dd);
    QString data=jsonDoc.toJson();
    return data;
}
/*!
 * \brief AIChatAssistant::updateConversationForChatview
 * Show conversation in chatview, e.g. as bubbles
 * \return
 */
void AIChatAssistant::updateConversationForChatview()
{
    chatmodel->clear();
    for(auto it=ja_messages.begin();it!=ja_messages.end();++it){
        QJsonObject obj=it->toObject();
        QString role=obj["role"].toString();
        const QString cnt=obj["content"].toString();
        if(role=="user"){
            addMessage(cnt,Sender::Me);
        }else if(role=="assistant"){
            if(obj["content"].toString().isEmpty()) continue;
            if(!obj.contains("tool_calls") || obj["tool_calls"].toArray().isEmpty()){
                // only normal answers
                addMessage(cnt,Sender::Them);
            }
        }
    }
}
/*!
 * \brief read streamed conversation and update textBrowser
 * \param data bytes read from the reply since the last call
 * \param endOfStream true when the reply has finished
 */
void AIChatAssistant::updateStreamedConversation(const QByteArray &data, bool endOfStream)
{
    // reads end anywhere, m_sse keeps a partial event until the next read completes it
    const llm::SseCallback onEvent=[this](const llm::SseEvent &ev){
        m_response+=streamDeltaText(ev.data);
        collectStreamedData(ev.data);
    };
    m_sse.feed(std::string_view(data.constData(),static_cast<size_t>(data.size())),onEvent);
    if(endOfStream){
        m_sse.finish(onEvent);
    }
    if(!m_response.isEmpty()){
        // show what is known so far, it is added to the conversation when the answer is complete
        updateConversationForChatview();
        addMessage(m_response,Sender::Them);
    }
}
/*!
 * \brief collect everything but plain text from one streamed event (openai or anthropic format)
 * i.e. tool calls, content blocks, reason for stopping and errors
 */
void AIChatAssistant::collectStreamedData(const std::string &eventData)
{
    const QJsonObject obj=QJsonDocument::fromJson(QByteArray::fromStdString(eventData)).object();
    const QString error=errorText(obj);
    if(!error.isEmpty()){
        m_streamError=error;
        return;
    }
    const QJsonArray arr=obj["choices"].toArray();
    if(arr.size()>0){
        const QJsonObject ja_choice=arr[0].toObject();
        if(ja_choice["finish_reason"].isString()) m_stopReason=ja_choice["finish_reason"].toString();
        const QJsonArray ja_calls=ja_choice["delta"].toObject()["tool_calls"].toArray();
        for(const QJsonValue &v:ja_calls){
            QJsonObject call=v.toObject();
            const int index=call["index"].toInt(0);
            QJsonObject &tc=m_streamToolCalls[index];
            QJsonObject fn=tc["function"].toObject();
            const QJsonObject dfn=call["function"].toObject();
            if(call.contains("id")&&!call["id"].toString().isEmpty()) tc["id"]=call["id"];
            tc["type"]="function";
            if(!dfn["name"].toString().isEmpty()) fn["name"]=fn["name"].toString()+dfn["name"].toString();
            fn["arguments"]=fn["arguments"].toString()+dfn["arguments"].toString();
            tc["function"]=fn;
        }
        return;
    }
    const QString type=obj["type"].toString();
    const int index=obj["index"].toInt(0);
    if(type=="content_block_start"){
        QJsonObject block=obj["content_block"].toObject();
        if(block["type"].toString()=="tool_use"){
            block["input"]=QString(); // arguments follow as fragments of text
        }
        m_streamBlocks[index]=block;
    }else if(type=="content_block_delta" && m_streamBlocks.contains(index)){
        const QJsonObject delta=obj["delta"].toObject();
        const QString deltaType=delta["type"].toString();
        QJsonObject &block=m_streamBlocks[index];
        if(deltaType=="text_delta"){
            block["text"]=block["text"].toString()+delta["text"].toString();
        }else if(deltaType=="input_json_delta"){
            block["input"]=block["input"].toString()+delta["partial_json"].toString();
        }else if(deltaType=="thinking_delta"){
            block["thinking"]=block["thinking"].toString()+delta["thinking"].toString();
        }else if(deltaType=="signature_delta"){
            block["signature"]=delta["signature"];
        }
    }else if(type=="message_delta"){
        const QJsonValue reason=obj["delta"].toObject()["stop_reason"];
        if(reason.isString()) m_stopReason=reason.toString();
    }
}
/*!
 * \brief text delta of one streamed event (openai or anthropic format)
 */
QString AIChatAssistant::streamDeltaText(const std::string &eventData)
{
    QJsonObject obj=QJsonDocument::fromJson(QByteArray::fromStdString(eventData)).object();
    QJsonArray arr=obj["choices"].toArray();
    if(arr.size()>0){
        QJsonObject ja_choice=arr[0].toObject();
        QJsonObject jo_delta=ja_choice["delta"].toObject();
        return jo_delta["content"].toString();
    }
    if(obj["type"].toString()=="content_block_delta"){
        return obj["delta"].toObject()["text"].toString();
    }
    return QString();
}
/*!
 * \brief generate json array with txs functions for AI provider
 * \return
 */
QJsonArray AIChatAssistant::makeFunctionsJsonArray(bool opanAIFormat) const
{
    QJsonArray ja_functions;
    if(opanAIFormat){
        for(ToolFunction tf:m_toolFunctions){
            QJsonObject jo_functionObject;
            jo_functionObject["type"]="function";
            QJsonObject jo_function;
            jo_function["name"]=tf.name;
            jo_function["description"]=tf.description;
            QStringList requiredParameters;
            if(tf.parameter.isEmpty()){
                jo_function["parameters"]=QJsonObject{
                    {"type","object"},
                    {"properties",QJsonObject()}
                };
            }else{
                QJsonObject jo_properties;
                QStringList parameters=tf.parameter.split("\n");
                foreach(const QString &param,parameters){
                    QStringList parts=param.split(":");
                    if(parts.size()==2){
                        QString paramName=parts[0].trimmed();
                        if(paramName.startsWith("*")){
                            paramName=paramName.mid(1);
                            requiredParameters.append(paramName);
                        }
                        QString paramDesc=parts[1].trimmed();
                        jo_properties[paramName]=QJsonObject{
                            {"type","string"},
                            {"description",paramDesc}
                        };
                    }
                }
                QJsonObject jo_params=QJsonObject{
                    {"type","object"},
                    {"properties",jo_properties}
                };
                if(!requiredParameters.isEmpty()){
                    jo_params["required"]=QJsonArray::fromStringList(requiredParameters);
                }
                jo_function["parameters"]=jo_params;
            }
            jo_functionObject["function"]=jo_function;
            ja_functions.append(jo_functionObject);
        }
    }else{
        // anthropic format
        for (const ToolFunction &tf : m_toolFunctions) {
            QJsonObject jo_tool;
            jo_tool["name"] = tf.name;
            jo_tool["description"] = tf.description;

            QJsonObject jo_properties;
            QJsonArray ja_required;

            if (!tf.parameter.isEmpty()) {
                const QStringList lines = tf.parameter.split("\n", Qt::SkipEmptyParts);
                for (const QString &line : lines) {
                    // split only on the first ':' so descriptions may contain colons
                    const int idx = line.indexOf(':');
                    if (idx < 0)
                        continue;

                    QString paramName = line.left(idx).trimmed();
                    const QString paramDesc = line.mid(idx + 1).trimmed();

                    if (paramName.startsWith('*')) {
                        paramName = paramName.mid(1).trimmed();
                        ja_required.append(paramName);
                    }
                    if (paramName.isEmpty())
                        continue;

                    jo_properties[paramName] = QJsonObject{
                        {"type", "string"},
                        {"description", paramDesc}
                    };
                }
            }

            QJsonObject jo_schema{
                {"type", "object"},
                {"properties", jo_properties}
            };
            if (!ja_required.isEmpty())
                jo_schema["required"] = ja_required;

            jo_tool["input_schema"] = jo_schema;
            ja_functions.append(jo_tool);
        }
    }

    return ja_functions;
}
/*! \brief handle tool calls from AI provider
 * This is used when the AI provider returns a function call instead of a text response
 * \param jo
 */
void AIChatAssistant::handleToolCall(QJsonObject jo)
{
    QJsonArray ja_toolCalls;
    QJsonArray ja_results;
    // iterate over tool calls and execute them
    const QJsonArray ja_requestedCalls=jo["tool_calls"].toArray();
    for(const QJsonValue &toolCall:ja_requestedCalls){
        const QJsonObject jo_toolCall=toolCall.toObject();
        const QString id=jo_toolCall["id"].toString();
        const QJsonObject jo_function=jo_toolCall["function"].toObject();
        const QString name=jo_function["name"].toString();
        // each call needs an answer, even if it can't be executed
        QString result="operation:failed, unknown function "+name;
        for(const ToolFunction &tf:std::as_const(m_toolFunctions)){
            if(tf.name!=name) continue;
            qDebug()<<"Tool call:"<<tf.name;
            result=tf.func(jo_function["arguments"].toString());
            break;
        }
        ja_toolCalls.append(QJsonObject{
            {"id",id},
            {"type","function"},
            {"function",jo_function}
        });
        ja_results.append(QJsonObject{
            {"role","tool"},
            {"tool_call_id",id},
            {"name",name},
            {"content",result}
        });
    }
    // one message with all tool calls, followed by the results
    QJsonObject jo_message{
        {"role","assistant"},
        {"content",jo["content"].toString()},
        {"tool_calls",ja_toolCalls}
    };
    if(jo.contains(anthropicContentKey)){
        jo_message[anthropicContentKey]=jo[anthropicContentKey];
    }
    ja_messages.append(jo_message);
    for(const QJsonValue &result:std::as_const(ja_results)){
        ja_messages.append(result);
    }
    slotSend(true); // send updated conversation to AI provider
}

void AIChatAssistant::addMessage(const QString &text, Sender sender)
{
    QStandardItem *item = new QStandardItem(text);
    item->setData(static_cast<int>(sender), Qt::UserRole);
    chatmodel->appendRow(item);
    chatView->scrollTo(chatmodel->indexFromItem(item));
}
/*!
 * \brief AIChatAssistant::insertTextAtCursor
 * \param text
 */
void AIChatAssistant::insertTextAtCursor(const QString &text)
{
    if(text.contains("```")){
        QStringList parts=text.split("```");
        if(parts.size()>1){
            parts=parts[1].split("\n");
            if(parts.size()>1 && (parts[0]=="latex" || parts[0].isEmpty()) ){
                // insert latex code
                // only insert part after begin/end document as AI tends to give complete example documents
                parts.removeFirst();
                int start=parts.indexOf("\\begin{document}");
                int end=parts.indexOf("\\end{document}");
                if(start>=0 && end>=0){
                    // look for usepackage
                    auto usepackage=parts.filter("\\usepackage");
                    qDebug()<<"Usepackage:"<<usepackage; // insert usepackage
                    parts=parts.mid(start+1,end-start-1);
                    // remove empty lines at beginning and end
                    while(parts.size()>0 && parts.first().isEmpty()){
                        parts.removeFirst();
                    }
                    while(parts.size()>0 && parts.last().isEmpty()){
                        parts.removeLast();
                    }
                }
                QString text=parts.join("\n");
                emit insertText(text);
                return;
            }
            if(parts.size()>1 && parts[0]=="javascript"){
                parts.removeFirst();
                QString script=parts.join("\n");
                emit executeMacro(script);
                return;
            }
            if(parts.size()>1 && parts[0]=="bash"){
                parts.removeFirst();
                // filter out all lines starting with %, e.g. %SCRIPT
                for(int i=0;i<parts.size();++i){
                    if(parts[i].startsWith("%")){
                        parts.removeAt(i);
                        --i;
                    }
                }
                QString script=parts.join("\n");
                emit executeMacro(script);
            }
        }
    }else{
        // check if text=""" ... """ is repeated
        // this is used to manipulate selected text
        const int i=text.indexOf("text=\"\"\"");
        if(i>=0){
            int l=text.indexOf("\"\"\"",i+8); // find second delimiter
            QString m_response=text.mid(i+8,l-8-i);
            emit insertText(m_response);
        }else{
            // insert whole text
            emit insertText(text);
        }
    }
}
/*!
 * \brief implementation of tool function "get_filename"
 * \param arg
 * \return
 */
QString AIChatAssistant::tfGetFilename(const QString arg) const
{
    QString fn=txsInstance->getCurrentFileName();
    return fn;
}
/*!
 * \brief list of files for the current document, e.g. for \include/\input
 * \param arg ignored
 * \return
 */
QString AIChatAssistant::tfGetListFiles(const QString arg) const
{
    QList<LatexDocument *> docs = txsInstance->currentEditorView()->document->getListOfDocs();
    QStringList fileNames;
    for(LatexDocument *doc:docs){
        fileNames.append(doc->getFileName());
    }
    return fileNames.join("\n");
}

QString AIChatAssistant::tfGetSelection(const QString arg) const
{
    QString selectedText;
    QEditor *ed = txsInstance->currentEditor();
    if(ed){
        QDocumentCursor cursor = ed->cursor();
        if(cursor.hasSelection()){
            selectedText = cursor.selectedText();
        }
    }
    return selectedText;
}
/*!
 * \brief provide complete text of current document to LLM
 * \param arg
 * \return
 */
QString AIChatAssistant::tfGetText(const QString arg) const
{
    if(arg.isEmpty()){
        LatexDocument *doc=txsInstance->documents.currentDocument;
        if(doc){
            return doc->text();
        }
    }
    return "";
}

QString AIChatAssistant::tfSetCursor(const QString arg) const
{
    qDebug()<<"set cursor to line:"<<arg;
    // split argument from { "line":"10" } to get line number
    QMap<QString, int> args=retrieveToolArguments(arg);
    if(!args.contains("line")) return "operation:failed, missing argument line";
    QEditor *ed = txsInstance->currentEditor();
    if(ed){
        QDocumentCursor cursor = ed->cursor();
        int ln=args["line"]; // line numbers start with 1 for user, but with 0 in cursor
        int col=args.value("column",0);
        if(ln<0 || ln>=ed->document()->lineCount()) return "operation:failed, invalid line number";
        cursor.moveTo(ln,col);
        ed->setCursor(cursor);
    }
    return "operation:success";
}
/*!
 * \brief perform selection from start to end position. If column is not given assume start of line of starting position, end of line for ending position
 * \param arg
 * \return
 */
QString AIChatAssistant::tfSetSelection(const QString arg) const
{
    qDebug()<<"set selection:"<<arg;
    QMap<QString, int> args=retrieveToolArguments(arg);
    if(!args.contains("startLine")) return "operation:failed, missing argument startLine";
    QEditor *ed = txsInstance->currentEditor();
    if(ed){
        QDocumentCursor cursor = ed->cursor();
        const int lineCount=ed->document()->lineCount();
        int ln=args["startLine"]; // line numbers start with 1 for user, but with 0 in cursor
        if(ln<0 || ln>=lineCount) return "operation:failed, invalid start line number";
        int col=args.value("startColumn",0);
        if(col<0 || col>ed->document()->line(ln).length()) return "operation:failed, invalid start column number";
        int endLine=args.value("endLine",ln);
        if(endLine<0 || endLine>=lineCount) return "operation:failed, invalid end line number";
        int endCol=args.value("endColumn",-1);
        if(endCol==-1){
            // assume end of line
            endCol=ed->document()->line(endLine).length();
        }
        if(endCol<0 || endCol>ed->document()->line(endLine).length()) return "operation:failed, invalid end column number";
        cursor.moveTo(ln,col);
        cursor.moveTo(endLine,endCol, QDocumentCursor::KeepAnchor);
        ed->setCursor(cursor);
    }
    return "operation:success";
}
/*!
 * \brief return position of current cursor, e.g. for tool function to set cursor position relative to it
 * \param arg
 * \return
 */
QString AIChatAssistant::tfGetCursorPosition(const QString arg) const
{
    QEditor *ed = txsInstance->currentEditor();
    if(ed){
        QDocumentCursor cursor = ed->cursor();
        int line=cursor.lineNumber(); // line numbers start with 1 for user, but with 0 in cursor
        int column=cursor.columnNumber();
        int lineAnchor=cursor.anchorLineNumber();
        int columnAnchor=cursor.anchorColumnNumber();
        return QString("line:%1,column:%2,anchorLine:%3,anchorColumn:%4").arg(line).arg(column).arg(lineAnchor).arg(columnAnchor);
    }
    return "";
}
/*!
 * \brief return text of a given line number
 * \param arg
 * \return
 */
QString AIChatAssistant::tfGetLineText(const QString arg) const
{
    QMap<QString, int> args=retrieveToolArguments(arg);
    if(!args.contains("line")) return "";
    int ln=args["line"]; // line numbers start with 1 for user, but with 0 in cursor
    LatexDocument *doc=txsInstance->currentEditorView()->document;
    if(doc){
        if(ln<0 || ln>=doc->lineCount()) return "operation:failed, invalid line number";
        return doc->line(ln).text();
    }
    return "";
}
/*!
 * \brief return length of given line number, e.g. for tool function to set cursor position relative to end of line
 * \param arg
 * \return
 */
QString AIChatAssistant::tfGetLineLength(const QString arg) const
{
    QMap<QString, int> args=retrieveToolArguments(arg);
    if(!args.contains("line")) return "";
    int ln=args["line"]; // line numbers start with 1 for user, but with 0 in cursor
    LatexDocument *doc=txsInstance->currentEditorView()->document;
    if(doc){
        if(ln<0 || ln>=doc->lineCount()) return "operation:failed, invalid line number";
        return QString::number(doc->line(ln).length());
    }
    return "";
}
/*!
 * \brief return number of lines of current document
 * \param arg
 * \return
 */
QString AIChatAssistant::tfGetNumberLines(const QString arg) const
{
    LatexDocument *doc=txsInstance->currentEditorView()->document;
    if(doc){
        return QString::number(doc->lineCount());
    }
    return "";
}
/*!
 * \brief return first line containing given text, e.g. for tool function to set cursor position relative to it
 * \param arg
 * \return
 */
QString AIChatAssistant::tfFindText(const QString arg, bool regExp) const
{
    QMap<QString, QString> args=retrieveToolArgumentsString(arg);
    if(!args.contains("text")) return "";
    QString text=args["text"]; // text to find
    // replace \\ with \ in text, as this is how it is given by LLMs in many cases
    text.replace("\\\\","\\");
    bool withinCurrentSelection=args.value("withinCurrentSelection")=="true";
    QEditor *ed=txsInstance->currentEditor();
    if(!ed) return "operation:failed, no editor";
    // don't use the search panel, it asks the user how to continue when the end of the document is reached
    QDocumentSearch::Options options=QDocumentSearch::Silent;
    if(regExp) options|=QDocumentSearch::RegExp;
    QDocumentSearch search(ed,text,options);
    if(withinCurrentSelection){
        search.setScope(ed->cursor());
    }else{
        search.setCursor(ed->cursor().selectionEnd());
    }
    search.next(false,false,false,false);
    const QDocumentCursor cursor=search.cursor();
    if(!cursor.isValid() || !cursor.hasSelection()) return "operation:failed, text not found after current cursor position";
    ed->setCursor(cursor);
    const QString selectedText=cursor.selectedText();
    QString result=QString("foundText:%1,line:%2,column:%3,length:%4").arg(selectedText).arg(cursor.lineNumber()).arg(cursor.startColumnNumber()).arg(selectedText.length());
    if(regExp){
        const QRegularExpression re(text,QRegularExpression::CaseInsensitiveOption);
        const QRegularExpressionMatch match=re.match(selectedText);
        QStringList submatches=match.capturedTexts();
        if(submatches.size()>1){
            submatches.removeFirst(); // complete match
            result+=",submatches:"+submatches.join(",");
        }
    }
    return result;
}
/*!
 * \brief replace selected text with given text
 * \param arg
 * \return
 */
QString AIChatAssistant::tfReplaceSelectedText(const QString arg) const
{
    QMap<QString, QString> args=retrieveToolArgumentsString(arg);
    if(!args.contains("text")) return "operation:failed, missing argument text";
    QString text=args["text"]; // text to replace with
    QEditor *ed=txsInstance->currentEditor();
    if(ed){
        QDocumentCursor cursor=ed->cursor();
        if(cursor.hasSelection()){
            cursor.replaceSelectedText(text);
            return "operation:success. Replaced selected text:"+text;
        }else{
            cursor.insertText(text);
            return "operation:success. Inserted text:"+text;
        }
    }
    return "operation:failed, no editor";
}

/*!
 * \brief return arguments for tool function, e.g. line number for set_cursor
 * Assumes integer arguments only, given as number or as string
 * \param parameter
 * \return
 */
QMap<QString, int> AIChatAssistant::retrieveToolArguments(const QString &parameter) const
{
    QJsonDocument doc=QJsonDocument::fromJson(parameter.toUtf8());
    QJsonObject obj=doc.object();
    QMap<QString, int> args;
    for(auto it=obj.begin();it!=obj.end();++it){
        // parameters are declared as string, i.e. {"line":"10"} is as valid as {"line":10}
        bool ok;
        const int value=it.value().toVariant().toInt(&ok);
        args[it.key()]=ok ? value : -1;
    }
    return args;
}
/*!
 * \brief return arguments for tool function, e.g. text
 * Assumes string arguments only
 * \param parameter
 * \return
 */
QMap<QString, QString> AIChatAssistant::retrieveToolArgumentsString(const QString &parameter) const
{
    QJsonDocument doc=QJsonDocument::fromJson(parameter.toUtf8());
    QJsonObject obj=doc.object();
    QMap<QString, QString> args;
    for(auto it=obj.begin();it!=obj.end();++it){
        args[it.key()]=it.value().toVariant().toString();
    }
    return args;
}
/*!
 * \brief register functions as tools for AI provider
 */
void AIChatAssistant::registerToolFunctions()
{
    m_toolFunctions<<ToolFunction{"get_filename","Get the name of the current file","",[this](QString input) { return this->tfGetFilename(); }};
    m_toolFunctions<<ToolFunction{"get_list_of_docs","Get the names of all files which are included in the current project","",[this](QString input) { return this->tfGetListFiles(); }};
    m_toolFunctions<<ToolFunction{"get_selection","Get selected text","",[this](QString input) { return this->tfGetSelection(); }};
    m_toolFunctions<<ToolFunction{"get_text","Get complete text of current document","",[this](QString input) { return this->tfGetText(); }};
    // example for function with arguments, e.g. to set cursor position
    // arguments are given as single string "arg:descript\narg2:desc2". "*arg:desc" means required argument, "arg:desc" means optional argument
    m_toolFunctions<<ToolFunction{"set_cursor","Set cursor to given line","*line:line number to put cursor\ncolumn:column number to put cursor",[this](QString input) { return this->tfSetCursor(input); }};
    m_toolFunctions<<ToolFunction{"get_cursor_position","Get the line number and column number of current cursor. Anchor line and anchor column as well","",[this](QString input) { return this->tfGetCursorPosition(); }};
    m_toolFunctions<<ToolFunction{"get_line_text","Get text of a given line","*line:line number of which text is wanted",[this](QString input) { return this->tfGetLineText(input); }};
    m_toolFunctions<<ToolFunction{"set_selection","Select text from start to end position. If column is not given assume start of line of starting position, end of line for ending position",
                                    "*startLine:line number to start selection\nstartColumn:start column number for selection\nendLine:line number to end selection\nendColumn:end column number for selection",[this](QString input) { return this->tfSetSelection(input); }};
    m_toolFunctions<<ToolFunction{"get_line_length","Get length of a given line","*line:line number for which line length is wanted",[this](QString input) { return this->tfGetLineLength(input); }};
    m_toolFunctions<<ToolFunction{"get_number_lines","Get number of lines of current document","",[this](QString input) { return this->tfGetNumberLines(input); }};
    m_toolFunctions<<ToolFunction{"find_text","Find text in current document and return first position (line,column,length) after the current cursor position. The result is also selected with the current cursor.","*text:search text\nwithinCurrentSelection:true if search is limited to current selected text",[this](QString input) { return this->tfFindText(input); }};
    m_toolFunctions<<ToolFunction{"find_regexp","Find regular expression in current document and return first position (line,column,length) after the current cursor position. The result is also selected with the current cursor. Submatches are also returned","*text:search text that contains a regular expression\nwithinCurrentSelection:true if search is limited to current selected text",[this](QString input) { return this->tfFindText(input,true); }};
    m_toolFunctions<<ToolFunction{"replace_selected_text","Replace selected text with given text. If no text is selected, insert given text at current cursor position","*text:text to replace with",[this](QString input) { return this->tfReplaceSelectedText(input); }};
}
/*!
 * \brief load query favourites from file
 */
void AIChatAssistant::loadFavourites()
{
    QString fn=config->configBaseDir+"/ai_conversation/favourites.json";
    QFile file(fn);
    if(file.open(QIODevice::ReadOnly)){
        QByteArray data=file.readAll();
        QJsonDocument doc=QJsonDocument::fromJson(data);
        QJsonObject obj=doc.object();
        QJsonArray ja_favourites=obj["favourites"].toArray();
        foreach(const QJsonValue &val,ja_favourites){
            QJsonObject jo=val.toObject();
            FavouriteQuery fq;
            fq.title=jo["title"].toString();
            fq.query=jo["query"].toString();
            m_favouriteQueries.append(fq);
        }
    }
    updateFavouriteMenu();
}

/*!
 * \brief save all favourites to a file for later reuse
 * Use simple json format
 */
void AIChatAssistant::storeFavourites()
{
    QString fn=config->configBaseDir+"/ai_conversation/favourites.json";
    QJsonObject dd;
    QJsonArray ja_favourites;
    foreach(FavouriteQuery fq,m_favouriteQueries){
        QJsonObject jo_favourite;
        jo_favourite["title"]=fq.title;
        jo_favourite["query"]=fq.query;
        ja_favourites.append(jo_favourite);
    }
    dd["favourites"]=ja_favourites;

    QJsonDocument jsonDoc(dd);
    QString data=jsonDoc.toJson();
    writeToFile(fn,data);
}

/*!
 * \brief update Favourite Menu in new chat button
 */
void AIChatAssistant::updateFavouriteMenu()
{
    m_newChatMenu->clear();
    m_newChatMenu->addAction(m_actShow);
    m_newChatMenu->addAction(m_actManageFavourites);
    m_newChatMenu->addSeparator();
    // fill with favourites
    foreach(FavouriteQuery fq,m_favouriteQueries){
        QAction *act=new QAction(fq.title,m_newChatMenu);
        act->setData(fq.query);
        connect(act,&QAction::triggered,[this,act](){
            QString query=act->data().toString();
            clearConversation();
            leEntry->setText(query);
            slotSend();
        });
        m_newChatMenu->addAction(act);
    }
}

/*! TODO
 *  - insert packages
 *  - detect new document/insert all
 *  - add to macros
 *  - modeltree for conversations
 *   + show summary of conversation in titles ?
 */

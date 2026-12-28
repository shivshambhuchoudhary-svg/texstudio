#ifndef Header_AIChatAssistant_T
#define Header_AIChatAssistant_T
#ifndef QT_NO_DEBUG

#include "mostQtHeaders.h"
#include "aichatassistant.h"
#include "testutil.h"
#include "texstudio.h"
#include <QtTest/QtTest>
#include <QNetworkProxy>
#include <QTcpServer>
#include <QTcpSocket>

extern Texstudio *txsInstance;

/// minimal http server on localhost which records requests and answers with prepared replies
class FakeAIServer: public QTcpServer{
public:
	struct Reply {
		QByteArray body;
		QByteArray contentType="application/json";
		QByteArray status="200 OK";
	};
	QList<Reply> replies; // consumed one per request. When there is none left, the request stays unanswered
	QList<QJsonObject> requests;

	FakeAIServer() {
		connect(this,&QTcpServer::newConnection,this,[this](){
			QTcpSocket *socket=nextPendingConnection();
			connect(socket,&QTcpSocket::disconnected,socket,&QObject::deleteLater);
			connect(socket,&QTcpSocket::readyRead,this,[this,socket](){
				QByteArray data=socket->property("received").toByteArray()+socket->readAll();
				socket->setProperty("received",data);
				const int headerEnd=data.indexOf("\r\n\r\n");
				if(headerEnd<0) return;
				static const QRegularExpression reLength("content-length: *(\\d+)",QRegularExpression::CaseInsensitiveOption);
				const int length=reLength.match(QString::fromLatin1(data.left(headerEnd))).captured(1).toInt();
				if(data.size()<headerEnd+4+length) return;
				socket->setProperty("received",QByteArray());
				requests<<QJsonDocument::fromJson(data.mid(headerEnd+4)).object();
				if(replies.isEmpty()) return;
				const Reply reply=replies.takeFirst();
				socket->write("HTTP/1.1 "+reply.status+"\r\nContent-Type: "+reply.contentType+"\r\nContent-Length: "
							  +QByteArray::number(reply.body.size())+"\r\nConnection: close\r\n\r\n"+reply.body);
				socket->disconnectFromHost();
			});
		});
		listen(QHostAddress::LocalHost);
	}
	void addSse(const QStringList &events) {
		QByteArray body;
		for(const QString &event:events) body+="data: "+event.toUtf8()+"\n\n";
		replies<<Reply{body,"text/event-stream"};
	}
};

/// assistant which talks to FakeAIServer. The AI configuration is restored afterwards
class AIChatProbe: public AIChatAssistant{
	struct Settings {
		int provider,maxTokens; QString url,model,systemPrompt; bool record,stream,functions;
	} saved;
public:
	AIChatProbe(const FakeAIServer &server, bool anthropic, bool stream) {
		saved={config->ai_provider,config->ai_maxTokens,config->ai_apiurl,config->ai_preferredModel,config->ai_systemPrompt,
			   config->ai_recordConversation,config->ai_streamResults,config->ai_useFunctions};
		config->ai_provider=3; // custom url
		config->ai_apiurl=QString("http://127.0.0.1:%1%2").arg(server.serverPort()).arg(anthropic ? "/v1/messages" : "/v1/chat/completions");
		config->ai_preferredModel="test-model";
		config->ai_systemPrompt="be brief";
		config->ai_recordConversation=false;
		config->ai_streamResults=stream;
		config->ai_useFunctions=true;
		networkManager->setProxy(QNetworkProxy::NoProxy);
	}
	~AIChatProbe() {
		config->ai_provider=saved.provider;
		config->ai_maxTokens=saved.maxTokens;
		config->ai_apiurl=saved.url;
		config->ai_preferredModel=saved.model;
		config->ai_systemPrompt=saved.systemPrompt;
		config->ai_recordConversation=saved.record;
		config->ai_streamResults=saved.stream;
		config->ai_useFunctions=saved.functions;
	}
	void ask(const QString &question) {
		setQueryText(question);
		executeQuery();
	}
	bool isIdle() const { return m_reply==nullptr; }
	/// texts shown to the user, errors are prefixed by !
	QStringList shown() const {
		QStringList result;
		for(int i=0;i<chatmodel->rowCount();++i){
			const QStandardItem *item=chatmodel->item(i);
			const bool isError=item->data(Qt::UserRole).toInt()==static_cast<int>(Sender::Error);
			result<<(isError ? "!" : "")+item->text();
		}
		return result;
	}
	QString callTool(const QString &name, const QString &arguments) const {
		for(const ToolFunction &tf:m_toolFunctions){
			if(tf.name==name) return tf.func(arguments);
		}
		return "no such tool";
	}
	QJsonObject toolParameters(const QString &name) const {
		const QJsonArray tools=makeFunctionsJsonArray(true);
		for(const QJsonValue &tool:tools){
			const QJsonObject function=tool.toObject()["function"].toObject();
			if(function["name"].toString()==name) return function["parameters"].toObject();
		}
		return QJsonObject();
	}
	QString response() const { return m_response; }
};

class AIChatAssistantTest: public QObject{
	Q_OBJECT
	QEditor *ed;
	static QString json(const QJsonValue &v) {
		return QString::fromUtf8(QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact));
	}
	static QStringList roles(const QJsonObject &request) {
		QStringList result;
		const QJsonArray messages=request["messages"].toArray();
		for(const QJsonValue &m:messages) result<<m.toObject()["role"].toString();
		return result;
	}
	static void addOpenAIText(FakeAIServer &server, bool stream, const QString &text) {
		if(stream){
			server.addSse({QString(R"({"choices":[{"delta":{"content":"%1"}}]})").arg(text.left(2)),
						   QString(R"({"choices":[{"delta":{"content":"%1"}}]})").arg(text.mid(2)),
						   R"({"choices":[{"delta":{},"finish_reason":"stop"}]})","[DONE]"});
		}else{
			server.replies<<FakeAIServer::Reply{QString(R"({"choices":[{"finish_reason":"stop","message":{"role":"assistant","content":"%1"}}]})").arg(text).toUtf8()};
		}
	}
	static void addAnthropicText(FakeAIServer &server, bool stream, const QString &text) {
		if(stream){
			server.addSse({R"({"type":"message_start","message":{}})",
						   R"({"type":"content_block_start","index":0,"content_block":{"type":"thinking","thinking":"","signature":""}})",
						   R"({"type":"content_block_delta","index":0,"delta":{"type":"signature_delta","signature":"sigText"}})",
						   R"({"type":"content_block_stop","index":0})",
						   R"({"type":"content_block_start","index":1,"content_block":{"type":"text","text":""}})",
						   QString(R"({"type":"content_block_delta","index":1,"delta":{"type":"text_delta","text":"%1"}})").arg(text),
						   R"({"type":"content_block_stop","index":1})",
						   R"({"type":"message_delta","delta":{"stop_reason":"end_turn"}})",
						   R"({"type":"message_stop"})"});
		}else{
			server.replies<<FakeAIServer::Reply{QString(R"({"type":"message","role":"assistant","stop_reason":"end_turn","content":[{"type":"thinking","thinking":"","signature":"sigText"},{"type":"text","text":"%1"}]})").arg(text).toUtf8()};
		}
	}
public:
	explicit AIChatAssistantTest(QEditor *editor) : ed(editor) {}
private slots:
	void streamDeltaText_data() {
		QTest::addColumn<QStringList>("reads");
		QTest::addColumn<QString>("text");

		QTest::newRow("openai") << QStringList({
				"data: {\"choices\":[{\"delta\":{\"content\":\"Hel\"}}]}\n\n"
				"data: {\"choices\":[{\"delta\":{\"content\":\"lo\"}}]}\n\ndata: [DONE]\n\n"})
			<< "Hello";
		QTest::newRow("openai event split across reads") << QStringList({
				"data: {\"choices\":[{\"delta\":{\"content\":\"Hel\"}}]}\n\ndata: {\"choi",
				"ces\":[{\"delta\":{\"content\":\"lo\"}}]}\r\n\r",
				"\ndata: [DONE]\n\n"})
			<< "Hello";
		QTest::newRow("anthropic") << QStringList({
				"event: message_start\ndata: {\"type\":\"message_start\",\"message\":{}}\n\n"
				"event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\"Hel\"}}\n\n",
				"event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\"lo\"}}\n\n"
				"event: message_stop\ndata: {\"type\":\"message_stop\"}\n\n"})
			<< "Hello";
	}

	void streamDeltaText() {
		QFETCH(QStringList, reads);
		QFETCH(QString, text);
		QString result;
		llm::SseParser parser;
		const llm::SseCallback onEvent=[&result](const llm::SseEvent &ev){
			result+=AIChatAssistant::streamDeltaText(ev.data);
		};
		for(const QString &read:reads){
			const QByteArray bytes=read.toUtf8();
			parser.feed(std::string_view(bytes.constData(),static_cast<size_t>(bytes.size())),onEvent);
		}
		parser.finish(onEvent);
		QEQUAL(result,text);
	}

	void toolCallOpenAI_data() {
		QTest::addColumn<bool>("stream");
		QTest::newRow("complete") << false;
		QTest::newRow("streamed") << true;
	}
	/// each request has to be handled once and the tool result has to stay in the conversation
	void toolCallOpenAI() {
		QFETCH(bool, stream);
		FakeAIServer server;
		AIChatProbe chat(server,false,stream);
		if(stream){
			server.addSse({R"({"choices":[{"delta":{"tool_calls":[{"index":0,"id":"call_1","function":{"name":"get_number_lines","arguments":""}}]}}]})",
						   R"({"choices":[{"delta":{"tool_calls":[{"index":0,"function":{"arguments":"{}"}}]}}]})",
						   R"({"choices":[{"delta":{"tool_calls":[{"index":1,"id":"call_2","function":{"name":"no_such_tool","arguments":"{}"}}]}}]})",
						   R"({"choices":[{"delta":{},"finish_reason":"tool_calls"}]})","[DONE]"});
		}else{
			server.replies<<FakeAIServer::Reply{R"({"choices":[{"finish_reason":"tool_calls","message":{"role":"assistant","content":null,"tool_calls":[
				{"id":"call_1","type":"function","function":{"name":"get_number_lines","arguments":"{}"}},
				{"id":"call_2","type":"function","function":{"name":"no_such_tool","arguments":"{}"}}]}}]})"};
		}
		addOpenAIText(server,stream,"first");
		addOpenAIText(server,stream,"second");

		chat.ask("question 1");
		QTRY_VERIFY(chat.isIdle());
		QEQUALLIST(chat.shown(),QStringList({"question 1","first"}));
		chat.ask("question 2");
		QTRY_VERIFY(chat.isIdle());
		QEQUALLIST(chat.shown(),QStringList({"question 1","first","question 2","second"}));

		QCOMPARE(server.requests.size(),3);
		QEQUALLIST(roles(server.requests[1]),QStringList({"system","user","assistant","tool","tool"}));
		QEQUALLIST(roles(server.requests[2]),QStringList({"system","user","assistant","tool","tool","assistant","user"}));
		const QJsonArray messages=server.requests[2]["messages"].toArray();
		QEQUAL(messages[3].toObject()["tool_call_id"].toString(),QString("call_1"));
		QVERIFY(messages[3].toObject()["content"].toString().toInt()>0);
		QEQUAL(messages[4].toObject()["tool_call_id"].toString(),QString("call_2"));
		QVERIFY(messages[4].toObject()["content"].toString().contains("failed"));
		QVERIFY(!messages[5].toObject().contains("tool_call_id"));
	}

	void toolCallAnthropic_data() { toolCallOpenAI_data(); }
	/// tool calls use content blocks and thinking has to be sent back unchanged while tools are running
	void toolCallAnthropic() {
		QFETCH(bool, stream);
		FakeAIServer server;
		AIChatProbe chat(server,true,stream);
		const QString thinking=R"({"type":"thinking","thinking":"","signature":"sigTool"})";
		if(stream){
			server.addSse({R"({"type":"message_start","message":{}})",
						   R"({"type":"content_block_start","index":0,"content_block":{"type":"thinking","thinking":"","signature":""}})",
						   R"({"type":"content_block_delta","index":0,"delta":{"type":"signature_delta","signature":"sigTool"}})",
						   R"({"type":"content_block_start","index":1,"content_block":{"type":"text","text":""}})",
						   R"({"type":"content_block_delta","index":1,"delta":{"type":"text_delta","text":"let me look"}})",
						   R"({"type":"content_block_start","index":2,"content_block":{"type":"tool_use","id":"toolu_1","name":"get_line_text","input":{}}})",
						   R"({"type":"content_block_delta","index":2,"delta":{"type":"input_json_delta","partial_json":"{\"line\":"}})",
						   R"({"type":"content_block_delta","index":2,"delta":{"type":"input_json_delta","partial_json":"\"0\"}"}})",
						   R"({"type":"content_block_start","index":3,"content_block":{"type":"tool_use","id":"toolu_2","name":"get_number_lines","input":{}}})",
						   R"({"type":"message_delta","delta":{"stop_reason":"tool_use"}})",
						   R"({"type":"message_stop"})"});
		}else{
			server.replies<<FakeAIServer::Reply{"{\"type\":\"message\",\"role\":\"assistant\",\"stop_reason\":\"tool_use\",\"content\":["+thinking.toUtf8()+R"(,
				{"type":"text","text":"let me look"},
				{"type":"tool_use","id":"toolu_1","name":"get_line_text","input":{"line":"0"}},
				{"type":"tool_use","id":"toolu_2","name":"get_number_lines","input":{}}]})"};
		}
		addAnthropicText(server,stream,"first");
		addAnthropicText(server,stream,"second");

		chat.ask("question 1");
		QTRY_VERIFY(chat.isIdle());
		QEQUALLIST(chat.shown(),QStringList({"question 1","first"}));
		chat.ask("question 2");
		QTRY_VERIFY(chat.isIdle());
		QEQUALLIST(chat.shown(),QStringList({"question 1","first","question 2","second"}));

		QCOMPARE(server.requests.size(),3);
		for(const QJsonObject &request:server.requests){
			QEQUAL(request["system"].toString(),QString("be brief"));
			QVERIFY(request["tools"].toArray().size()>5);
		}
		// answer to tool call
		QEQUALLIST(roles(server.requests[1]),QStringList({"user","assistant","user"}));
		QJsonArray messages=server.requests[1]["messages"].toArray();
		QJsonArray blocks=messages[1].toObject()["content"].toArray();
		QCOMPARE(blocks.size(),4);
		QEQUAL(json(blocks[0]),json(QJsonDocument::fromJson(thinking.toUtf8()).object()));
		QEQUAL(json(blocks[2]),json(QJsonObject{{"type","tool_use"},{"id","toolu_1"},{"name","get_line_text"},{"input",QJsonObject{{"line","0"}}}}));
		blocks=messages[2].toObject()["content"].toArray();
		QCOMPARE(blocks.size(),2);
		QEQUAL(blocks[0].toObject()["type"].toString(),QString("tool_result"));
		QEQUAL(blocks[0].toObject()["tool_use_id"].toString(),QString("toolu_1"));
		QEQUAL(blocks[1].toObject()["tool_use_id"].toString(),QString("toolu_2"));
		QVERIFY(blocks[1].toObject()["content"].toString().toInt()>0);
		// next question, thinking of finished turns is left out
		QEQUALLIST(roles(server.requests[2]),QStringList({"user","assistant","user","assistant","user"}));
		QVERIFY(!json(server.requests[2]["messages"]).contains("thinking"));
		QVERIFY(json(server.requests[2]["messages"]).contains("toolu_1"));
	}

	void requestFails_data() {
		QTest::addColumn<QByteArray>("body");
		QTest::addColumn<QByteArray>("contentType");
		QTest::addColumn<QByteArray>("status");
		QTest::addColumn<QString>("shown");
		const QByteArray json="application/json";
		QTest::newRow("openai/anthropic") << QByteArray(R"({"type":"error","error":{"type":"not_found_error","message":"no such model"}})") << json << QByteArray("404 Not Found") << "no such model";
		QTest::newRow("message") << QByteArray(R"({"message":"Unauthorized key"})") << json << QByteArray("401 Unauthorized") << "Unauthorized key";
		QTest::newRow("error text") << QByteArray(R"({"error":"model is loading"})") << json << QByteArray("503 Service Unavailable") << "model is loading";
		QTest::newRow("no json") << QByteArray("<html/>") << QByteArray("text/html") << QByteArray("502 Bad Gateway") << "Bad Gateway";
		QTest::newRow("error within stream") << QByteArray("data: {\"choices\":[{\"delta\":{\"content\":\"part\"}}]}\n\ndata: {\"error\":{\"message\":\"overloaded\"}}\n\n")
											 << QByteArray("text/event-stream") << QByteArray("200 OK") << "overloaded";
		QTest::newRow("empty answer") << QByteArray(R"({"choices":[{"finish_reason":"length","message":{"role":"assistant","content":""}}]})") << json << QByteArray("200 OK") << "length";
	}
	/// the reason given by the server is shown and the failed question is not part of the next request
	void requestFails() {
		QFETCH(QByteArray, body);
		QFETCH(QByteArray, contentType);
		QFETCH(QByteArray, status);
		QFETCH(QString, shown);
		FakeAIServer server;
		AIChatProbe chat(server,false,true);
		server.replies<<FakeAIServer::Reply{body,contentType,status};
		addOpenAIText(server,true,"answer");
		chat.ask("question 1");
		QTRY_VERIFY(chat.isIdle());
		QVERIFY2(!chat.shown().isEmpty() && chat.shown().last().startsWith("!") && chat.shown().last().contains(shown),qPrintable(chat.shown().join("||")));
		chat.ask("question 2");
		QTRY_VERIFY(chat.isIdle());
		QCOMPARE(server.requests.size(),2);
		QEQUALLIST(roles(server.requests[1]),QStringList({"system","user"}));
		QEQUALLIST(chat.shown(),QStringList({"question 2","answer"}));
	}

	/// some servers ignore the request to stream
	void answerNotStreamed() {
		FakeAIServer server;
		AIChatProbe chat(server,false,true);
		addOpenAIText(server,false,"answer");
		chat.ask("question");
		QTRY_VERIFY(chat.isIdle());
		QEQUALLIST(chat.shown(),QStringList({"question","answer"}));
	}

	void stopRequest() {
		FakeAIServer server;
		AIChatProbe chat(server,false,false);
		chat.ask("question 1");
		QTRY_COMPARE(server.requests.size(),1);
		QVERIFY(!chat.isIdle());
		chat.executeQuery(); // same button stops
		QVERIFY(chat.isIdle());
		addOpenAIText(server,false,"answer");
		chat.ask("question 2");
		QTRY_VERIFY(chat.isIdle());
		QEQUALLIST(roles(server.requests[1]),QStringList({"system","user"}));
		QEQUALLIST(chat.shown(),QStringList({"question 2","answer"}));
	}

	/// a late answer must not end up in a new conversation
	void newConversationDuringRequest() {
		FakeAIServer server;
		AIChatProbe chat(server,false,false);
		chat.ask("question 1");
		QTRY_COMPARE(server.requests.size(),1);
		chat.clearConversation();
		QVERIFY(chat.isIdle());
		QEQUALLIST(chat.shown(),QStringList());
	}

	void toolArguments() {
		FakeAIServer server;
		AIChatProbe chat(server,false,false);
		ed->setText("abc\ndefg\nabc",false);
		// arguments are declared as string, but models send numbers as well
		QEQUAL(chat.callTool("get_line_text",R"({"line":"1"})"),QString("defg"));
		QEQUAL(chat.callTool("get_line_text",R"({"line":1})"),QString("defg"));
		QEQUAL(chat.callTool("get_line_length",R"({"line":"1"})"),QString("4"));
		QVERIFY(chat.callTool("get_line_text",R"({"line":"x"})").contains("failed"));
		QEQUAL(chat.callTool("set_selection",R"({"startLine":"1","startColumn":"1","endLine":"1","endColumn":"3"})"),QString("operation:success"));
		QEQUAL(chat.callTool("get_selection","{}"),QString("ef"));
		for(const QString &tool:{QString("find_text"),QString("find_regexp")}){
			const QJsonObject parameters=chat.toolParameters(tool);
			QEQUALLIST(parameters["properties"].toObject().keys(),QStringList({"text","withinCurrentSelection"}));
			QEQUAL(json(parameters["required"]),QString("[[\"text\"]]"));
		}
		ed->setText("",false);
		ed->document()->setClean();
	}

	void findText() {
		FakeAIServer server;
		AIChatProbe chat(server,false,false);
		ed->setText("abc\ndefg\nABC",false);
		// QEQUAL would search twice. Starts after cursor, never asks the user to restart from the beginning
		chat.callTool("set_cursor",R"({"line":"0"})");
		QCOMPARE(chat.callTool("find_text",R"({"text":"abc"})"),QString("foundText:abc,line:0,column:0,length:3"));
		QCOMPARE(chat.callTool("find_text",R"({"text":"abc","withinCurrentSelection":"false"})"),QString("foundText:ABC,line:2,column:0,length:3"));
		QVERIFY(chat.callTool("find_text",R"({"text":"abc"})").contains("not found"));
		QCOMPARE(chat.callTool("get_selection","{}"),QString("ABC")); // unchanged
		chat.callTool("set_selection",R"({"startLine":"1"})");
		QVERIFY(chat.callTool("find_text",R"({"text":"abc","withinCurrentSelection":true})").contains("not found"));
		QCOMPARE(chat.callTool("find_text",R"({"text":"ef","withinCurrentSelection":true})"),QString("foundText:ef,line:1,column:1,length:2"));
		chat.callTool("set_cursor",R"({"line":"0"})");
		QCOMPARE(chat.callTool("find_regexp",R"({"text":"(d)(e)f"})"),QString("foundText:def,line:1,column:0,length:3,submatches:d,e"));
		ed->setText("",false);
		ed->document()->setClean();
	}

	/// menu entry used to crash when called a second time
	void openWindowTwice() {
		FakeAIServer server;
		AIChatProbe chat(server,false,false); // sets a provider
		QVERIFY(QMetaObject::invokeMethod(txsInstance,"aiChat"));
		QVERIFY(QMetaObject::invokeMethod(txsInstance,"aiChat"));
		int visible=0;
		const QWidgetList widgets=QApplication::topLevelWidgets();
		for(QWidget *w:widgets){
			if(w->isVisible() && (qobject_cast<AIChatAssistant *>(w) || w->findChild<AIChatAssistant *>()) && !qobject_cast<QMainWindow *>(w)){
				++visible;
				QVERIFY(qobject_cast<QTextEdit *>(w->focusWidget())); // query can be typed right away
				w->close();
			}
		}
		QCOMPARE(visible,1);
	}
};

#endif // QT_NO_DEBUG
#endif // Header_AIChatAssistant_T

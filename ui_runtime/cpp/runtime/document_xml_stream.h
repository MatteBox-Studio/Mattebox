#pragma once
#include <QIODevice>
#include <QList>
#include <QXmlStreamReader>
#include <expat.h>
#include <cstring>

namespace DocumentPreview {
// SAX callbacks are bounded by one 8KiB input chunk. A single huge text node
// cannot make the consumer wait for its closing tag or allocate its whole body.
class DocumentXmlStream final {
    struct Token {QXmlStreamReader::TokenType type;QString name,text;QXmlStreamAttributes attributes;};
    QIODevice &m_input;
    XML_Parser m_parser=nullptr;
    QList<Token> m_tokens;
    Token m_current{QXmlStreamReader::NoToken,{},{},{}};
    bool m_failed=false,m_finished=false;int m_depth=0;
    static QString localName(const XML_Char *name){
        const auto *separator=std::strrchr(name,'|');return QString::fromUtf8(separator?separator+1:name);
    }
public:
    explicit DocumentXmlStream(QIODevice &input):m_input(input),m_parser(XML_ParserCreateNS(nullptr,'|')){
        if(!m_parser){m_failed=true;return;}
        XML_SetUserData(m_parser,this);
        XML_SetElementHandler(m_parser,[](void *data,const XML_Char *name,const XML_Char **attributes){
            auto &self=*static_cast<DocumentXmlStream *>(data);if(++self.m_depth>128){self.m_failed=true;XML_StopParser(self.m_parser,XML_FALSE);return;}
            Token token{QXmlStreamReader::StartElement,localName(name),{},{}};
            for(auto **item=attributes;*item;item+=2)token.attributes.append(QXmlStreamAttribute(QString(),localName(*item),QString::fromUtf8(item[1])));
            self.m_tokens.append(std::move(token));
        },[](void *data,const XML_Char *name){auto &self=*static_cast<DocumentXmlStream *>(data);--self.m_depth;self.m_tokens.append({QXmlStreamReader::EndElement,localName(name),{},{}});});
        XML_SetCharacterDataHandler(m_parser,[](void *data,const XML_Char *text,int length){
            auto &self=*static_cast<DocumentXmlStream *>(data);self.m_tokens.append({QXmlStreamReader::Characters,{},QString::fromUtf8(text,length),{}});
        });
        XML_SetStartDoctypeDeclHandler(m_parser,[](void *data,const XML_Char *,const XML_Char *,const XML_Char *,int){
            auto &self=*static_cast<DocumentXmlStream *>(data);self.m_failed=true;XML_StopParser(self.m_parser,XML_FALSE);
        });
    }
    ~DocumentXmlStream(){if(m_parser)XML_ParserFree(m_parser);}
    DocumentXmlStream(const DocumentXmlStream &)=delete;
    DocumentXmlStream &operator=(const DocumentXmlStream &)=delete;
    QXmlStreamReader::TokenType readNext(){
        while(m_tokens.isEmpty()&&!m_failed&&!m_finished){
            const auto bytes=m_input.read(8192);m_finished=bytes.isEmpty();
            if(XML_Parse(m_parser,bytes.constData(),int(bytes.size()),m_finished?XML_TRUE:XML_FALSE)==XML_STATUS_ERROR)m_failed=true;
        }
        if(m_failed){m_tokens.clear();m_current={QXmlStreamReader::Invalid,{},{},{}};}
        else if(m_tokens.isEmpty())m_current={QXmlStreamReader::EndDocument,{},{},{}};
        else m_current=m_tokens.takeFirst();
        return m_current.type;
    }
    bool atEnd()const{return m_current.type==QXmlStreamReader::EndDocument||m_current.type==QXmlStreamReader::Invalid;}
    bool hasError()const{return m_failed;}
    bool isStartElement()const{return m_current.type==QXmlStreamReader::StartElement;}
    bool isEndElement()const{return m_current.type==QXmlStreamReader::EndElement;}
    bool isCharacters()const{return m_current.type==QXmlStreamReader::Characters;}
    QStringView name()const{return m_current.name;}
    QStringView text()const{return m_current.text;}
    const QXmlStreamAttributes &attributes()const{return m_current.attributes;}
};
}

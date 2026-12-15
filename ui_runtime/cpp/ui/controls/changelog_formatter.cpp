#include "changelog_formatter.h"
#include "../theme/theme.h"
#include <QRegularExpression>
#include <QStringList>
#include <cmath>

namespace {
const QRegularExpression trailing("\\s+$"), bullet("^([ \\t]*)[-+*]\\s+(.+)$");
const QRegularExpression fencePattern("^\\s*```"), heading("^#{1,6}\\s+");
QString clean(QString line) { return line.remove(trailing); }
QString escaped(QString text) {
    return text.replace('&',"&amp;").replace('<',"&lt;").replace('>',"&gt;");
}
QString inlined(const QString &text) {
    static const QRegularExpression code("`([^`]+)`"), bold("\\*\\*([^*]+)\\*\\*");
    auto value=escaped(text);
    value.replace(code,"<code style='background-color: rgba(127,127,127,0.20); padding: 1px 4px; border-radius: 3px;'>\\1</code>");
    return value.replace(bold,"<b>\\1</b>");
}
int depth(const QString &indent) {
    int width=0;
    for(auto c:indent)width+=c=='\t'?4:1;
    return qBound(0,width/2,3);
}
int nextDepth(const QStringList &lines,int start) {
    for(int i=start;i<lines.size();++i) {
        const auto line=clean(lines[i]);
        if(line.isEmpty())continue;
        const auto match=bullet.match(line);
        return match.hasMatch()?depth(match.captured(1)):-1;
    }
    return -1;
}
bool ancestor(const QStringList &lines,int start,int target) {
    for(int i=start;i>=0;--i) {
        const auto line=clean(lines[i]);
        if(line.isEmpty())continue;
        const auto match=bullet.match(line);
        if(!match.hasMatch())return false;
        const int candidate=depth(match.captured(1));
        if(candidate<target)return false;
        if(candidate==target)return true;
    }
    return false;
}
QStringList cells(QString line) {
    line=line.trimmed();
    if(line.startsWith('|'))line.remove(0,1);
    if(line.endsWith('|'))line.chop(1);
    auto result=line.split('|');
    for(auto &cell:result)cell=cell.trimmed();
    return result;
}
bool divider(const QStringList &values,int count) {
    static const QRegularExpression pattern("^:?-{3,}:?$");
    if(values.size()!=count)return false;
    for(const auto &value:values)if(!pattern.match(value).hasMatch())return false;
    return true;
}
}

QVariantList ChangelogFormatter::sections(const QString &text) {
    QVariantList result;
    QString title;
    QStringList body;
    const auto flush=[&] {
        if(!title.isEmpty())result.append(QVariantMap{{"title",title},{"body",body.join('\n').trimmed()}});
        title.clear();body.clear();
    };
    for(const auto &raw:text.split(QRegularExpression("\\r?\\n"))) {
        const auto line=clean(raw);
        if(line.startsWith("## ")) {flush();title=line.mid(3).trimmed();}
        else if(!title.isEmpty())body.append(line);
    }
    flush();
    return result;
}

QString ChangelogFormatter::html(const QString &text,qreal scale,bool alignProse) {
    if(!std::isfinite(scale)||scale<=0)scale=1;
    const auto spaced=[scale](int value){return QString::number(qRound(value*1.12*scale));};
    const auto lines=text.split(QRegularExpression("\\r?\\n"));
    // Lists retain the audited hanging indent. Ordinary content aligns with
    // their first-level text, rather than escaping to the document's edge.
    const QString proseMargin=alignProse?" margin-left: 28px;":QString();
    QStringList output;
    bool fence=false;
    QString language;
    for(int i=0;i<lines.size();++i) {
        const auto line=clean(lines[i]);
        if(fencePattern.match(line).hasMatch()) {
            language=fence?QString():QString(line).remove(fencePattern).trimmed().toLower();
            fence=!fence;continue;
        }
        if(fence) {
            QString color;
            if(language=="diff") {
                if(line.startsWith('-'))color=" color: #df6464;";
                else if(line.startsWith('+'))color=" color: #399c63;";
            }
            output.append("<p style='margin-top: "+spaced(4)+"px; margin-bottom: "+spaced(4)
                +"px; line-height: 118%;"+proseMargin+color+"'><code>"+(line.isEmpty()?QString("&nbsp;"):escaped(line))+"</code></p>");
            continue;
        }
        if(line.isEmpty())continue;
        if(line.contains('|')&&i+1<lines.size()) {
            const auto headers=cells(line);
            if(headers.size()>1&&divider(cells(lines[i+1]),headers.size())) {
                QString table="<table width='100%' border='1' cellspacing='0' cellpadding='5' style='border-color: #7f7f7f;"+proseMargin+"'><tr>";
                for(const auto &value:headers)table+="<td><b>"+inlined(value)+"</b></td>";
                table+="</tr>";i+=2;
                while(i<lines.size()&&lines[i].trimmed().contains('|')) {
                    const auto row=cells(lines[i]);
                    if(row.size()!=headers.size())break;
                    table+="<tr>";
                    for(const auto &value:row)table+="<td>"+inlined(value)+"</td>";
                    table+="</tr>";++i;
                }
                output.append(table+"</table>");--i;continue;
            }
        }
        const auto head=heading.match(line);
        if(head.hasMatch()) {
            int level=0;while(level<line.size()&&line[level]=='#')++level;
            const int size=Theme::headingFontPixels();
            output.append("<p style='margin-top: "+spaced(10)+"px; margin-bottom: "+spaced(8)
                +"px; margin-left: "+QString(alignProse?"28":"0")+"px; font-size: "+QString::number(qRound(size*scale))
                +"px; font-weight: 500; line-height: 118%;'>"+inlined(line.mid(head.capturedLength()))+"</p>");
            continue;
        }
        const auto item=bullet.match(line);
        if(item.hasMatch()) {
            const int current=depth(item.captured(1)),next=nextDepth(lines,i+1);
            const int normal=current==0?9:6;
            const int top=current==1&&next>current?10:normal;
            const int bottom=current>0&&next<=0&&ancestor(lines,i-1,0)?20:
                current>1&&next<=1&&ancestor(lines,i-1,1)?11:normal;
            const QString font=current==0&&next>current?" font-size: "+QString::number(qRound(Theme::bodyFontPixels()*scale))+"px;":QString();
            output.append("<p style='margin-top: "+spaced(top)+"px; margin-bottom: "+spaced(bottom)
                +"px; margin-left: "+QString::number(28+current*20)+"px; text-indent: -14px;"
                +font+" line-height: 118%;'>&#8226;&nbsp;"+inlined(item.captured(2))+"</p>");
            continue;
        }
        output.append("<p style='margin-top: "+spaced(8)+"px; margin-bottom: "+spaced(10)
            +"px; line-height: 118%;"+proseMargin+"'>"+inlined(line)+"</p>");
    }
    return output.join(QString());
}

#pragma once

// Syntax colors for generated code and SQL (keywords, strings, numbers, types, comments) taken
// from the theme's code tokens; re-highlights itself when the theme changes.

#include <QRegularExpression>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <vector>

class QTextDocument;

namespace ea::gui {

class CodeHighlighter : public QSyntaxHighlighter {
    Q_OBJECT
public:
    enum class Language { Generic, Sql };
    explicit CodeHighlighter(QTextDocument* document, Language language = Language::Generic);

protected:
    void highlightBlock(const QString& text) override;

private:
    enum class Role { Keyword, Type, Number, String, Variable, Comment };
    struct Rule {
        QRegularExpression pattern;
        Role role;
    };
    QTextCharFormat format(Role role) const;

    std::vector<Rule> m_rules;
    QRegularExpression m_blockCommentStart{QStringLiteral("/\\*")};
    QRegularExpression m_blockCommentEnd{QStringLiteral("\\*/")};
};

} // namespace ea::gui

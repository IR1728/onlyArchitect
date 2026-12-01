#include "CodeHighlighter.hpp"

#include <QStringList>
#include <QTextDocument>

#include "DarkTheme.hpp"
#include "ThemeManager.hpp"

namespace ea::gui {

namespace {

QString wordsPattern(const QStringList& words) {
    return QStringLiteral("\\b(?:%1)\\b").arg(words.join('|'));
}

} // namespace

CodeHighlighter::CodeHighlighter(QTextDocument* document, Language language) : QSyntaxHighlighter(document) {
    using Opt = QRegularExpression::PatternOption;
    if (language == Language::Sql) {
        const QStringList keywords = {"SELECT", "FROM", "WHERE", "AND", "OR", "NOT", "INSERT", "INTO", "VALUES", "UPDATE",
                                      "SET", "DELETE", "CREATE", "TABLE", "DROP", "ALTER", "JOIN", "LEFT", "RIGHT", "INNER",
                                      "OUTER", "ON", "AS", "GROUP", "BY", "ORDER", "HAVING", "LIMIT", "OFFSET", "DISTINCT",
                                      "NULL", "IS", "IN", "LIKE", "BETWEEN", "UNION", "ALL", "CASE", "WHEN", "THEN", "ELSE",
                                      "END", "COUNT", "SUM", "AVG", "MIN", "MAX", "PRIMARY", "KEY", "INDEX", "BEGIN", "COMMIT",
                                      "ROLLBACK", "PRAGMA", "WITH", "EXISTS", "DESC", "ASC"};
        m_rules.push_back({QRegularExpression(wordsPattern(keywords), Opt::CaseInsensitiveOption), Role::Keyword});
        m_rules.push_back({QRegularExpression(QStringLiteral("\\bt_[A-Za-z_]+\\b")), Role::Type}); // EA tables
    } else {
        const QStringList keywords = {
            "class", "struct", "interface", "enum", "public", "private", "protected", "static", "const", "virtual",
            "override", "final", "abstract", "extends", "implements", "import", "package", "namespace", "using",
            "return", "if", "else", "for", "while", "do", "switch", "case", "break", "continue", "new", "delete",
            "this", "self", "def", "pass", "from", "as", "try", "catch", "except", "finally", "throw", "raise",
            "true", "false", "True", "False", "None", "null", "nullptr", "void", "async", "await", "lambda", "in",
            "is", "not", "and", "or", "template", "typename", "include", "pragma", "once", "readonly", "get", "set"};
        m_rules.push_back({QRegularExpression(wordsPattern(keywords)), Role::Keyword});
        m_rules.push_back({QRegularExpression(QStringLiteral("\\b(?:int|long|short|float|double|bool|boolean|char|byte|string|"
                                                             "String|auto|var|object|decimal|uint|size_t|std)\\b")),
                           Role::Type});
        m_rules.push_back({QRegularExpression(QStringLiteral("\\b[A-Z][A-Za-z0-9_]*\\b")), Role::Type});
        m_rules.push_back({QRegularExpression(QStringLiteral("(?:^|\\s)#\\s*[a-z]+")), Role::Keyword}); // preprocessor
        m_rules.push_back({QRegularExpression(QStringLiteral("@[A-Za-z_]+")), Role::Variable});         // annotations
    }
    m_rules.push_back({QRegularExpression(QStringLiteral("\\b[0-9]+(?:\\.[0-9]+)?[fFlLuU]?\\b")), Role::Number});
    m_rules.push_back({QRegularExpression(QStringLiteral("\"(?:[^\"\\\\]|\\\\.)*\"|'(?:[^'\\\\]|\\\\.)*'")), Role::String});
    m_rules.push_back({QRegularExpression(language == Language::Sql ? QStringLiteral("--[^\\n]*")
                                                                    : QStringLiteral("//[^\\n]*|(?:^|\\s)#(?!\\s*[a-z]+\\b)[^\\n]*")),
                       Role::Comment});

    // Colors come from the active scheme: repaint everything when it changes
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, [this]() { rehighlight(); });
}

QTextCharFormat CodeHighlighter::format(Role role) const {
    const auto& s = m3();
    QTextCharFormat f;
    switch (role) {
        case Role::Keyword: f.setForeground(s.codeKeyword); f.setFontWeight(QFont::DemiBold); break;
        case Role::Type: f.setForeground(s.codeType); break;
        case Role::Number: f.setForeground(s.codeNumber); break;
        case Role::String: f.setForeground(s.codeString); break;
        case Role::Variable: f.setForeground(s.codeVariable); break;
        case Role::Comment: f.setForeground(s.codeComment); f.setFontItalic(true); break;
    }
    return f;
}

void CodeHighlighter::highlightBlock(const QString& text) {
    // Later rules win (strings and comments over keywords inside them)
    for (const auto& rule : m_rules) {
        const QTextCharFormat f = format(rule.role);
        for (auto it = rule.pattern.globalMatch(text); it.hasNext();) {
            const auto m = it.next();
            setFormat(static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedLength()), f);
        }
    }
    // /* block comments */ across lines
    setCurrentBlockState(0);
    qsizetype start = previousBlockState() == 1 ? 0 : text.indexOf(m_blockCommentStart);
    while (start >= 0) {
        const auto end = m_blockCommentEnd.match(text, start);
        qsizetype length;
        if (!end.hasMatch()) {
            setCurrentBlockState(1);
            length = text.length() - start;
        } else {
            length = end.capturedEnd() - start;
        }
        setFormat(static_cast<int>(start), static_cast<int>(length), format(Role::Comment));
        start = text.indexOf(m_blockCommentStart, start + length);
    }
}

} // namespace ea::gui

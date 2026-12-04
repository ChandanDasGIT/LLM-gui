#pragma once

#include "modelManager/search/modelfit.h"

#include <QAbstractListModel>
#include <QNetworkAccessManager>
#include <QPointer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <vector>

class ModelManagerWrap;
class QNetworkReply;

// One row per search result. A result opened with toggle() also holds its variants (Ollama
// tags or Hugging Face quants), each with its size, fit badge and the name to install.
class SearchResultModel : public QAbstractListModel {
    Q_OBJECT
    QML_ANONYMOUS

public:
    struct Row {
        QString name;
        QString description;
        QString details;
        bool uncensored = false;
        bool expanded = false;
        bool loading = false;
        QString best;                  // the best download for this machine, "sizing…", or why there is none
        QString note;                  // under the variants: an error, or why none are shown
        QVariantList variants;         // name, label, details, badge, badgeLevel, installed, current, blocked
    };
    enum Roles { NameRole = Qt::UserRole + 1, DescriptionRole, DetailsRole, UncensoredRole, ExpandedRole,
                 LoadingRole, BestRole, NoteRole, VariantsRole };

    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    // Keeps the rows that stay (same name, same place) so the list does not jump.
    void setRows(std::vector<Row> rows);

private:
    std::vector<Row> rows_;
};

// The model search of one site: ollama.com ("ollama", read from its HTML pages) or Hugging Face
// ("huggingface", its JSON API, GGUF repos only). Results come a page at a time; the censorship
// filter is a guess from words in the name, description and tags. With "uncensored" the site is
// searched for the query plus each uncensored word, and the results are merged. Every result's
// downloads are read in the background, so results can be sorted by size or by fit for this machine.
class SearchWrap : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(ModelManagerWrap* manager READ manager WRITE setManager NOTIFY managerChanged)
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY queryChanged)
    Q_PROPERTY(int censorship READ censorship WRITE setCensorship NOTIFY censorshipChanged)   // 0 all, 1 censored, 2 uncensored
    Q_PROPERTY(int sortOrder READ sortOrder WRITE setSortOrder NOTIFY sortOrderChanged)       // modelfit::SortOrder
    Q_PROPERTY(int category READ category WRITE setCategory NOTIFY categoryChanged)           // modelfit::Category
    Q_PROPERTY(QVariantList categories READ categories NOTIFY sourceChanged)                  // name, tip
    Q_PROPERTY(SearchResultModel* results READ results CONSTANT)
    Q_PROPERTY(bool loading READ loading NOTIFY stateChanged)
    Q_PROPERTY(bool hasMore READ hasMore NOTIFY stateChanged)
    Q_PROPERTY(QString status READ status NOTIFY stateChanged)

public:
    explicit SearchWrap(QObject* parent = nullptr);
    ~SearchWrap() override;

    QString source() const { return source_; }
    void setSource(const QString& source);
    ModelManagerWrap* manager() const { return manager_; }
    void setManager(ModelManagerWrap* manager);
    QString query() const { return query_; }
    void setQuery(const QString& query);
    int censorship() const { return censorship_; }
    void setCensorship(int censorship);
    int sortOrder() const { return sortOrder_; }
    void setSortOrder(int order);
    int category() const { return category_; }
    void setCategory(int category);
    QVariantList categories() const;
    SearchResultModel* results() { return &results_; }
    bool loading() const { return loading_; }
    bool hasMore() const { return hasMore_; }
    QString status() const { return status_; }

    // The site's address; only tests change it.
    void setBaseUrl(const QString& url) { baseUrl_ = url; }

    // A new search for the query (the most popular models when it is empty). Switching the filter
    // to or from "uncensored", or to a category that is searched differently, searches again.
    Q_INVOKABLE void search();
    Q_INVOKABLE void more();
    // Opens or closes the result of that name.
    Q_INVOKABLE void toggle(const QString& name);

signals:
    void sourceChanged();
    void managerChanged();
    void queryChanged();
    void censorshipChanged();
    void sortOrderChanged();
    void categoryChanged();
    void stateChanged();

private:
    struct Variant {
        QString installName;           // empty: cannot be installed
        QString label;
        QString details;
        long long sizeBytes = 0;
        QString blocked;               // why it cannot be installed, or empty
    };
    struct Item {
        QString name;
        QString description;
        QString details;
        bool uncensored = false;
        bool inCategory = true;        // passes the word or embedding check of the searched category
        bool gated = false;
        bool expanded = false;
        bool loading = false;
        bool loaded = false;
        bool attempted = false;        // its downloads were asked for (a failure is not retried in the background)
        QString error;
        std::vector<Variant> variants;
    };
    struct Reply {
        bool ok = false;
        QByteArray body;
        QByteArray link;
        QString error;
    };

    bool isOllama() const { return source_ != QStringLiteral("huggingface"); }
    modelfit::CategorySearch categorySearch(int category) const;
    // The category as it is searched: "Fits my GPU" searches like "All".
    static int searchedAs(int category);
    QString siteName() const;
    QNetworkReply* get(const QString& path, bool fragment, const std::function<void(const Reply&)>& done);
    struct Stream {                    // one site search: the query, or the query plus one word
        QString query;
        int page = 0;                  // ollama.com: the last page read
        QString nextPath;              // Hugging Face: the next page, from the Link header
        bool hasMore = true;
        bool running = false;
        QString error;                 // this round's failure, as a status line
        std::vector<Item> batch;       // this round's results, merged when every stream has answered
    };

    void fetchPage();
    void onPage(std::size_t stream, const Reply& reply);
    void mergeRound();
    Item* findItem(const QString& name);
    void fetchVariants(const QString& name);
    void readNextSizes();
    void setState(bool loading, const QString& status);
    void rebuild();

    QString source_ = QStringLiteral("ollama");
    QPointer<ModelManagerWrap> manager_;
    QString query_;
    int censorship_ = 0;
    int sortOrder_ = 0;
    int category_ = 0;
    int searchedCategory_ = 0;         // the category of the running search
    bool filterStatus_ = false;        // the status line is the filter's note
    SearchResultModel results_;
    bool loading_ = false;
    bool hasMore_ = false;
    QString status_;

    QString baseUrl_;
    QNetworkAccessManager network_;
    QList<QPointer<QNetworkReply>> pageReplies_;
    int generation_ = 0;               // a new search ignores the answers of the last one
    bool searched_ = false;
    int pending_ = 0;                  // streams still to answer this round
    int sizing_ = 0;                   // download lists being read
    QList<QPointer<QNetworkReply>> sizeReplies_;
    std::vector<Stream> streams_;
    std::vector<Item> items_;
};

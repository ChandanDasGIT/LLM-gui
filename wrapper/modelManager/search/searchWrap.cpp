#include "wrapper/modelManager/search/searchWrap.h"

#include "wrapper/common/appSession/appSessionWrap.h"
#include "wrapper/modelManager/modelManagerWrap.h"

#include "modelManager/search/huggingface.h"
#include "modelManager/search/modelfit.h"
#include "modelManager/search/ollamalibrary.h"

#include <QLocale>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QVariantMap>

namespace {

constexpr int timeoutMs = 20000;
constexpr int parallelSizeReads = 4;

std::string_view view(const QByteArray& bytes)
{
    return std::string_view(bytes.constData(), std::size_t(bytes.size()));
}

QString qs(const std::string& text)
{
    return QString::fromStdString(text);
}

QString count(long long n)
{
    if (n >= 1'000'000) return QString::number(double(n) / 1e6, 'f', 1) + QStringLiteral("M");
    if (n >= 1'000) return QString::number(double(n) / 1e3, 'f', 1) + QStringLiteral("K");
    return QString::number(n);
}

QString joined(const std::vector<std::string>& parts, const QString& separator)
{
    QStringList out;
    for (const auto& p : parts) out << qs(p);
    return out.join(separator);
}

} // namespace

// ---------------------------------------------------------------- SearchResultModel

int SearchResultModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : int(rows_.size());
}

QVariant SearchResultModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= rowCount()) return {};
    const Row& r = rows_[std::size_t(index.row())];
    switch (role) {
    case NameRole: return r.name;
    case DescriptionRole: return r.description;
    case DetailsRole: return r.details;
    case UncensoredRole: return r.uncensored;
    case ExpandedRole: return r.expanded;
    case LoadingRole: return r.loading;
    case BestRole: return r.best;
    case NoteRole: return r.note;
    case VariantsRole: return r.variants;
    default: return {};
    }
}

QHash<int, QByteArray> SearchResultModel::roleNames() const
{
    return {
        {NameRole, "name"}, {DescriptionRole, "description"}, {DetailsRole, "details"},
        {UncensoredRole, "uncensored"}, {ExpandedRole, "expanded"}, {LoadingRole, "loading"}, {BestRole, "best"},
        {NoteRole, "note"}, {VariantsRole, "variants"},
    };
}

void SearchResultModel::setRows(std::vector<Row> rows)
{
    std::size_t same = 0;
    while (same < rows.size() && same < rows_.size() && rows[same].name == rows_[same].name) ++same;
    if (same < rows_.size()) {
        beginRemoveRows({}, int(same), int(rows_.size()) - 1);
        rows_.resize(same);
        endRemoveRows();
    }
    for (std::size_t i = 0; i < same; ++i) {
        const Row& a = rows_[i];
        const Row& b = rows[i];
        const bool changed = a.description != b.description || a.details != b.details || a.uncensored != b.uncensored
                             || a.expanded != b.expanded || a.loading != b.loading || a.best != b.best || a.note != b.note
                             || a.variants != b.variants;
        rows_[i] = b;
        if (changed) emit dataChanged(index(int(i)), index(int(i)));
    }
    if (rows.size() > same) {
        beginInsertRows({}, int(same), int(rows.size()) - 1);
        for (std::size_t i = same; i < rows.size(); ++i) rows_.push_back(std::move(rows[i]));
        endInsertRows();
    }
}

// ---------------------------------------------------------------- SearchWrap

SearchWrap::SearchWrap(QObject* parent) : QObject(parent), results_(this)
{
    connect(AppSessionWrap::instance(), &AppSessionWrap::currentModelChanged, this, &SearchWrap::rebuild);
}

SearchWrap::~SearchWrap()
{
    for (QNetworkReply* reply : network_.findChildren<QNetworkReply*>()) {
        reply->disconnect(this);
        reply->abort();
    }
}

void SearchWrap::setSource(const QString& source)
{
    if (source == source_) return;
    source_ = source;
    emit sourceChanged();
}

void SearchWrap::setManager(ModelManagerWrap* manager)
{
    if (manager == manager_) return;
    if (manager_) manager_->disconnect(this);
    manager_ = manager;
    if (manager_) {
        connect(manager_, &ModelManagerWrap::installedChanged, this, &SearchWrap::rebuild);
        connect(manager_, &ModelManagerWrap::filterChanged, this, &SearchWrap::rebuild);
        connect(manager_, &ModelManagerWrap::hardwareChanged, this, &SearchWrap::rebuild);
    }
    emit managerChanged();
    rebuild();
}

void SearchWrap::setQuery(const QString& query)
{
    if (query == query_) return;
    query_ = query;
    emit queryChanged();
}

void SearchWrap::setCensorship(int censorship)
{
    if (censorship == censorship_ || censorship < 0 || censorship > 2) return;
    const bool wasUncensored = censorship_ == 2;
    censorship_ = censorship;
    emit censorshipChanged();
    if (searched_ && wasUncensored != (censorship_ == 2)) search();
    else rebuild();
}

modelfit::CategorySearch SearchWrap::categorySearch(int category) const
{
    return modelfit::categorySearch(modelfit::Category(category), isOllama());
}

int SearchWrap::searchedAs(int category)
{
    return category == int(modelfit::Category::FitsGpu) ? int(modelfit::Category::All) : category;
}

QVariantList SearchWrap::categories() const
{
    QVariantList out;
    for (int i = 0; i < modelfit::categoryCount; ++i) {
        const auto c = categorySearch(i);
        out << QVariantMap{{"name", qs(c.name)}, {"tip", qs(c.tip)}};
    }
    return out;
}

void SearchWrap::setCategory(int category)
{
    if (category == category_ || category < 0 || category >= modelfit::categoryCount) return;
    category_ = category;
    emit categoryChanged();
    if (searched_ && searchedAs(category_) != searchedCategory_) search();
    else rebuild();
}

void SearchWrap::setSortOrder(int order)
{
    if (order == sortOrder_ || order < 0 || order > int(modelfit::SortOrder::BestFit)) return;
    sortOrder_ = order;
    emit sortOrderChanged();
    rebuild();
}

QString SearchWrap::siteName() const
{
    return isOllama() ? QStringLiteral("ollama.com") : QStringLiteral("Hugging Face");
}

QNetworkReply* SearchWrap::get(const QString& path, bool fragment, const std::function<void(const Reply&)>& done)
{
    const QString base = !baseUrl_.isEmpty() ? baseUrl_
                         : isOllama()        ? QStringLiteral("https://ollama.com")
                                             : QStringLiteral("https://huggingface.co");
    QNetworkRequest request(QUrl(base + path));
    request.setTransferTimeout(timeoutMs);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("LLM-gui"));
    if (fragment) request.setRawHeader("HX-Request", "true");
    QNetworkReply* reply = network_.get(request);
    connect(reply, &QNetworkReply::finished, this, [reply, done] {
        reply->deleteLater();
        if (reply->error() == QNetworkReply::OperationCanceledError) return;
        Reply r;
        r.ok = reply->error() == QNetworkReply::NoError;
        r.body = reply->readAll();
        r.link = reply->rawHeader("Link");
        if (!r.ok) r.error = reply->errorString();
        done(r);
    });
    return reply;
}

void SearchWrap::setState(bool loading, const QString& status)
{
    filterStatus_ = false;
    loading_ = loading;
    status_ = status;
    emit stateChanged();
}

void SearchWrap::search()
{
    ++generation_;
    for (const auto& reply : std::as_const(pageReplies_))
        if (reply) reply->abort();
    for (const auto& reply : std::as_const(sizeReplies_))
        if (reply) reply->abort();
    pageReplies_.clear();
    sizeReplies_.clear();
    pending_ = 0;
    sizing_ = 0;
    searched_ = true;
    items_.clear();
    streams_.clear();
    searchedCategory_ = searchedAs(category_);
    // One search for each category word and uncensored word together.
    const std::string query = query_.toStdString();
    std::vector<std::string> categoryWords = categorySearch(searchedCategory_).words;
    if (categoryWords.empty()) categoryWords = {""};
    std::vector<std::string> uncensoredWords{""};
    if (censorship_ == 2) uncensoredWords = modelfit::uncensoredSearchWords();
    for (const auto& categoryWord : categoryWords) {
        for (const auto& uncensoredWord : uncensoredWords) {
            Stream stream;
            stream.query = qs(modelfit::withWord(modelfit::withWord(query, categoryWord), uncensoredWord));
            streams_.push_back(std::move(stream));
        }
    }
    hasMore_ = false;
    rebuild();
    fetchPage();
}

void SearchWrap::more()
{
    if (pending_ > 0 || !hasMore_) return;
    fetchPage();
}

void SearchWrap::fetchPage()
{
    pageReplies_.clear();
    pending_ = 0;
    const int generation = generation_;
    const auto category = categorySearch(searchedCategory_);
    for (std::size_t i = 0; i < streams_.size(); ++i) {
        Stream& stream = streams_[i];
        stream.running = stream.hasMore;
        stream.error.clear();
        if (!stream.running) continue;
        QString path;
        bool fragment = false;
        if (isOllama()) {
            path = qs(ollamalibrary::searchPath(stream.query.toStdString(), stream.page + 1, category.ollamaCapabilities));
            fragment = stream.page > 0;
        } else {
            path = stream.nextPath.isEmpty()
                       ? qs(huggingface::searchPath(stream.query.toStdString(), category.huggingFacePipeline))
                       : stream.nextPath;
        }
        ++pending_;
        pageReplies_ << get(path, fragment, [this, generation, i](const Reply& r) {
            if (generation == generation_) onPage(i, r);
        });
    }
    if (pending_ > 0) setState(true, QStringLiteral("Searching %1…").arg(siteName()));
}

void SearchWrap::onPage(std::size_t index, const Reply& r)
{
    const auto category = categorySearch(searchedCategory_);
    Stream& stream = streams_[index];
    stream.running = false;
    if (!r.ok) {
        stream.hasMore = false;
        stream.error = QStringLiteral("Could not reach %1: %2. Search needs an internet connection.").arg(siteName(), r.error);
        if (--pending_ == 0) mergeRound();
        return;
    }
    if (isOllama()) {
        const auto page = ollamalibrary::parseSearch(view(r.body));
        ++stream.page;
        stream.hasMore = page.hasMore && !page.models.empty();
        for (const auto& m : page.models) {
            Item item;
            item.name = qs(m.name);
            item.description = qs(m.description);
            QStringList details;
            if (m.downloads >= 0) details << count(m.downloads) + QStringLiteral(" downloads");
            if (!m.sizes.empty()) details << joined(m.sizes, QStringLiteral(", "));
            if (!m.capabilities.empty()) details << joined(m.capabilities, QStringLiteral(", "));
            item.details = details.join(QStringLiteral(" · "));
            item.uncensored = modelfit::looksUncensored(m.name + " " + m.description);
            item.inCategory = modelfit::containsAnyWord(m.name + " " + m.description, category.words);
            if (category.ollamaSkipEmbedding)
                for (const auto& capability : m.capabilities)
                    if (capability == "embedding") item.inCategory = false;
            stream.batch.push_back(std::move(item));
        }
    } else {
        std::string error;
        const auto repos = huggingface::parseSearch(view(r.body), &error);
        if (!error.empty()) {
            stream.hasMore = false;
            stream.error = QStringLiteral("Hugging Face sent an answer that could not be read: %1").arg(qs(error));
            if (--pending_ == 0) mergeRound();
            return;
        }
        stream.nextPath = qs(huggingface::nextPath(view(r.link)));
        stream.hasMore = !stream.nextPath.isEmpty() && !repos.empty();
        for (const auto& repo : repos) {
            Item item;
            item.name = qs(repo.id);
            QStringList details{count(repo.downloads) + QStringLiteral(" downloads"), count(repo.likes) + QStringLiteral(" likes")};
            if (!repo.pipeline.empty()) details << qs(repo.pipeline);
            if (!repo.licence.empty()) details << QStringLiteral("licence: ") + qs(repo.licence);
            if (repo.gated) details << QStringLiteral("gated");
            item.details = details.join(QStringLiteral(" · "));
            std::string words = repo.id;
            for (const auto& tag : repo.tags) words += " " + tag;
            item.uncensored = modelfit::looksUncensored(words);
            item.inCategory = modelfit::containsAnyWord(words, category.words);
            item.gated = repo.gated;
            stream.batch.push_back(std::move(item));
        }
    }
    if (--pending_ == 0) mergeRound();
}

// Every stream of this round has answered: their results are added in stream order, each model once.
void SearchWrap::mergeRound()
{
    QString error;
    bool anyOk = false;
    hasMore_ = false;
    for (Stream& stream : streams_) {
        for (Item& item : stream.batch) {
            bool known = false;
            for (const auto& existing : items_)
                if (existing.name == item.name) known = true;
            if (!known) items_.push_back(std::move(item));
        }
        stream.batch.clear();
        if (!stream.error.isEmpty() && error.isEmpty()) error = stream.error;
        else if (stream.error.isEmpty()) anyOk = true;
        hasMore_ = hasMore_ || stream.hasMore;
    }
    pageReplies_.clear();
    QString status;
    if (!error.isEmpty()) status = anyOk ? QStringLiteral("Part of the search failed. ") + error : error;
    else if (items_.empty()) status = QStringLiteral("No models found.");
    setState(false, status);
    rebuild();
    readNextSizes();
}

SearchWrap::Item* SearchWrap::findItem(const QString& name)
{
    for (auto& item : items_)
        if (item.name == name) return &item;
    return nullptr;
}

void SearchWrap::toggle(const QString& name)
{
    Item* item = findItem(name);
    if (!item) return;
    item->expanded = !item->expanded;
    if (item->expanded && !item->loaded && !item->loading) fetchVariants(item->name);   // also after a failure
    rebuild();
}

// The download lists of the results not read yet, a few at a time, in the site's order.
void SearchWrap::readNextSizes()
{
    bool started = false;
    for (auto& item : items_) {
        if (sizing_ >= parallelSizeReads) break;
        if (item.attempted || item.loading) continue;
        fetchVariants(item.name);
        started = true;
    }
    if (started) rebuild();
}

void SearchWrap::fetchVariants(const QString& name)
{
    Item* item = findItem(name);
    item->loading = true;
    item->attempted = true;
    item->error.clear();
    ++sizing_;
    const QString path = isOllama() ? qs(ollamalibrary::tagsPath(name.toStdString()))
                                    : qs(huggingface::filesPath(name.toStdString()));
    const int generation = generation_;
    sizeReplies_ << get(path, false, [this, name, generation](const Reply& r) {
        if (generation != generation_) return;
        --sizing_;
        Item* item = findItem(name);
        if (!item) return;
        item->loading = false;
        if (!r.ok) {
            item->error = QStringLiteral("Could not read the list: %1").arg(r.error);
            rebuild();
            readNextSizes();
            return;
        }
        item->loaded = true;
        item->variants.clear();
        if (isOllama()) {
            for (const auto& t : ollamalibrary::parseTags(view(r.body))) {
                Variant v;
                v.installName = qs(t.name);
                v.label = qs(t.name);
                QStringList details{qs(t.sizeText)};
                if (!t.context.empty()) details << qs(t.context) + QStringLiteral(" context");
                if (!t.input.empty()) details << qs(t.input);
                v.details = details.join(QStringLiteral(" · "));
                v.sizeBytes = t.sizeBytes;
                item->variants.push_back(std::move(v));
            }
        } else {
            std::string error;
            for (const auto& q : huggingface::parseFiles(view(r.body), name.toStdString(), &error)) {
                Variant v;
                v.installName = qs(q.installName);
                v.label = q.quant.empty() ? qs(q.file) : qs(q.quant);
                v.details = qs(modelfit::sizeText(q.sizeBytes)) + QStringLiteral(" · ") + qs(q.file);
                v.sizeBytes = q.sizeBytes;
                if (item->gated) v.blocked = QStringLiteral("Gated: needs a Hugging Face login, Ollama cannot pull it");
                else if (q.split) v.blocked = QStringLiteral("Split into several files: Ollama may not load it");
                else if (q.quant.empty()) v.blocked = QStringLiteral("No quant name in the file name: download it and use Manual");
                else if (q.sharedQuant) v.blocked = QStringLiteral("Another file has the same quant: Ollama cannot tell which one; download it and use Manual");
                else if (q.inFolder) v.blocked = QStringLiteral("In a subfolder: Ollama may not find it; download it and use Manual");
                item->variants.push_back(std::move(v));
            }
            if (!error.empty()) item->error = QStringLiteral("The file list could not be read: %1").arg(qs(error));
        }
        rebuild();
        readNextSizes();
    });
}

void SearchWrap::rebuild()
{
    const auto filter = modelfit::Censorship(censorship_);
    const bool showAll = manager_ && manager_->showAll();
    const Hardware hardware = manager_ ? manager_->hardware() : Hardware{};
    const QString current = AppSessionWrap::instance()->currentModel();
    const auto order = modelfit::SortOrder(sortOrder_);
    const bool byFit = categorySearch(category_).byFit;
    const bool noGpu = hardware.gpuName.empty() || hardware.vramBytes <= 0;
    std::vector<SearchResultModel::Row> rows;
    std::vector<modelfit::Best> bests;
    int hidden = 0;
    bool sizing = false;
    for (const auto& item : items_) {
        sizing = sizing || item.loading || !item.attempted;
        if (!modelfit::passes(filter, item.uncensored) || !item.inCategory) {
            ++hidden;
            continue;
        }
        SearchResultModel::Row row;
        row.name = item.name;
        row.description = item.description;
        row.details = item.details;
        row.uncensored = item.uncensored;
        row.expanded = item.expanded;
        row.loading = item.loading;
        row.note = item.error;

        std::vector<std::size_t> installable;   // positions in item.variants
        std::vector<long long> installableSizes;
        for (std::size_t i = 0; i < item.variants.size(); ++i) {
            if (item.variants[i].installName.isEmpty() || !item.variants[i].blocked.isEmpty()) continue;
            installable.push_back(i);
            installableSizes.push_back(item.variants[i].sizeBytes);
        }
        const auto best = modelfit::bestOf(installableSizes, hardware);
        if (byFit && !(best.known && best.fit == modelfit::Fit::FitsGpu)) {
            ++hidden;
            continue;
        }
        bests.push_back(best);
        if (item.loading) row.best = QStringLiteral("sizing…");
        else if (!item.loaded) row.best = item.attempted ? QStringLiteral("size unknown") : QString();
        else if (!best.known) row.best = QStringLiteral("nothing installable");
        else {
            const Variant& v = item.variants[installable[best.index]];
            row.best = QStringLiteral("best: %1 · %2 · %3")
                           .arg(v.label, qs(modelfit::sizeText(v.sizeBytes)), qs(modelfit::fitText(best.fit)));
        }

        std::vector<long long> sizes;
        for (const auto& v : item.variants) sizes.push_back(v.sizeBytes);
        int tooBig = 0;
        for (std::size_t i : modelfit::sortDownloads(sizes, hardware, order)) {
            const Variant& v = item.variants[i];
            const auto fit = modelfit::rateFit(v.sizeBytes, hardware);
            if (fit == modelfit::Fit::TooBig && !showAll) {
                ++tooBig;
                continue;
            }
            const bool installed = manager_ && !v.installName.isEmpty() && manager_->isInstalled(v.installName);
            row.variants << QVariantMap{
                {"name", v.installName},
                {"label", v.label},
                {"details", v.details},
                {"badge", qs(modelfit::fitText(fit))},
                {"badgeLevel", fit == modelfit::Fit::FitsGpu ? 0 : fit == modelfit::Fit::TooBig ? 2 : 1},
                {"installed", installed},
                {"current", !v.installName.isEmpty() && (v.installName == current || v.installName + ":latest" == current)},
                {"blocked", v.blocked},
            };
        }
        if (row.note.isEmpty() && item.loaded) {
            if (item.variants.empty()) row.note = QStringLiteral("Nothing to install here.");
            else if (tooBig > 0)
                row.note = QStringLiteral("%1 too big for this machine; tick \"show all\" to see %2.")
                               .arg(tooBig)
                               .arg(tooBig == 1 ? "it" : "them");
        }
        rows.push_back(std::move(row));
    }
    std::vector<SearchResultModel::Row> sorted;
    for (std::size_t i : modelfit::sortResults(bests, order)) sorted.push_back(std::move(rows[i]));
    results_.setRows(std::move(sorted));

    QString note;
    if (byFit && noGpu && !items_.empty())
        note = QStringLiteral("No graphics card was found on this machine, so no download fits a GPU.");
    else if (!items_.empty() && hidden == int(items_.size()))
        note = byFit && sizing ? QStringLiteral("Reading download sizes…")
                               : QStringLiteral("None of the %1 results loaded so far match the filter.%2")
                                     .arg(items_.size())
                                     .arg(hasMore_ ? QStringLiteral(" Load more, or change the filter.") : QString());
    if (loading_) return;
    if (!note.isEmpty()) {
        if (note != status_) setState(false, note);
        filterStatus_ = true;
    } else if (filterStatus_) {
        setState(false, QString());
    }
}

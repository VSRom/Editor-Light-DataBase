#include <QThread>
#include <QMetaObject>
#include <QMetaType>
#include <QTimer>
#include <QSettings>
#include <QCoreApplication>
#include <algorithm>

#include "MainController.h"
#include "DatabaseWorker.h"
#include "TableRepository.h"
#include "QtMetaTypes.h"

MainController::MainController(const QStringList& fonts, QObject* parent)
    : QObject(parent), fonts_(fonts) {

    qRegisterMetaType<Hash>("Hash");
    qRegisterMetaType<Map>("Map");
    qRegisterMetaType<QMap<QString, QString>>("QMap<QString,QString>");
    qRegisterMetaType<FilterList>("FilterList");
    qRegisterMetaType<TableRepository::ColumnInfo>("TableRepository::ColumnInfo");
    qRegisterMetaType<QList<TableRepository::ColumnInfo>>("QList<TableRepository::ColumnInfo>");
    qRegisterMetaType<vsc::ConnectionParameters>("vsc::ConnectionParameters");

    tablesModel_ = new StringListModel(this);
    tableModel_ = new TableDataModel(this);
    consoleModel_ = new TableDataModel(this);
    filtersModel_ = new FilterModel(this);

    connect(filtersModel_, &FilterModel::filtersChanged, this, [this] {
        if (filterTimer_) filterTimer_->start();
    });

    filterTimer_ = new QTimer(this); filterTimer_->setSingleShot(true); filterTimer_->setInterval(400);
    connect(filterTimer_, &QTimer::timeout, this, &MainController::flushFilters);

    noteTimer_ = new QTimer(this); noteTimer_->setSingleShot(true); noteTimer_->setInterval(800);
    connect(noteTimer_, &QTimer::timeout, this, &MainController::saveNote);

    notePath_ = QCoreApplication::applicationDirPath() + "/notepad.ini";
    loadNote();
}
MainController::~MainController() {
    endSession();
}

int MainController::totalPages() const {
    int t = (totalRows_ + pageSize_ - 1) / pageSize_;
    return t <= 0 ? 1 : t;
}

void MainController::setPageSize(int size) {
    size = std::clamp(size, 1, 500);
    if (pageSize_ == size)
        return;

    const int firstRow = currentPage_ * pageSize_;
    pageSize_ = size;
    currentPage_ = firstRow / pageSize_;
    emit pageInfoChanged();
    reloadCurrentPage();
}

quint64 MainController::startRequest(Kind k, const QString& table, const QStringList& expected, const QVariantMap& payload) {
    const quint64 id = nextId_++;
    pending_.insert(id, PendingReq{ k, table, expected, {}, payload });

    return id;
}
void MainController::setCurrentTable(const QString& v) {
    if (currentTable_ == v)return;
    currentTable_ = v;

    emit currentTableChanged();
}
void MainController::setSearchText(const QString& v) {
    if (searchText_ == v)
        return;

    searchText_ = v;

    emit searchTextChanged();
    filterTimer_->start();
}
void MainController::setBusy(bool v) {
    if (busy_ == v)
        return;

    busy_ = v;

    emit busyChanged();
}
void MainController::beginSession(vsc::ConnectionParameters params) {
    endSession();

    switch(params.type) {
    case vsc::DbTypes::sqlite: dbTypeCache_ = "sqlite"; break;
    case vsc::DbTypes::mysql:  dbTypeCache_ = "mysql"; break;
    case vsc::DbTypes::psql:   dbTypeCache_ = "postgresql"; break;
    case vsc::DbTypes::access: dbTypeCache_ = "access"; break;
    case vsc::DbTypes::oracle: dbTypeCache_ = "oracle"; break;
    case vsc::DbTypes::none:   dbTypeCache_.clear(); break;

    }

    setBusy(true);
    errorMessage_.clear();

    emit errorChanged();

    statusText_ = tr("Connecting to database...");

    emit statusChanged();

    workerThread_ = new QThread(this);
    worker_ = new DatabaseWorker();
    worker_->moveToThread(workerThread_);

    connect(worker_, &DatabaseWorker::tablesLoaded, this, &MainController::onTablesLoaded);
    connect(worker_, &DatabaseWorker::tablesError, this, &MainController::onTablesError);
    connect(worker_, &DatabaseWorker::selectFinished, this, &MainController::onSelectFinished);
    connect(worker_, &DatabaseWorker::selectError, this, &MainController::onSelectError);
    connect(worker_, &DatabaseWorker::columnsLoaded, this, &MainController::onColumnsLoaded);
    connect(worker_, &DatabaseWorker::columnsError, this, &MainController::onColumnsError);
    connect(worker_, &DatabaseWorker::typesDbLoaded, this, &MainController::onTypesDbLoaded);
    connect(worker_, &DatabaseWorker::operationCompleted,  this, &MainController::onOperationCompleted);
    connect(worker_, &DatabaseWorker::tableDropped, this, &MainController::onTableDropped);
    connect(worker_, &DatabaseWorker::tableRenamed, this, &MainController::onTableRenamed);
    connect(worker_, &DatabaseWorker::queryRowsReady, this, &MainController::onQueryRowsReady);
    connect(worker_, &DatabaseWorker::queryAffected, this, &MainController::onQueryAffected);
    connect(worker_, &DatabaseWorker::queryFinished, this, &MainController::onQueryFinished);
    connect(worker_, &DatabaseWorker::queryError, this, &MainController::onQueryError);

    connect(worker_, &DatabaseWorker::rowsMayHaveChanged, this, [this](const QString& table) {
        if (table == currentTable_)
            reloadCurrentPage();
    });

    connect(worker_, &DatabaseWorker::errorOccurred, this, &MainController::onWorkerError);
    connect(worker_, &DatabaseWorker::connectionOpened, this, &MainController::onSessionOpened);
    connect(workerThread_, &QThread::finished, worker_, &QObject::deleteLater);

    workerThread_->start();

    QMetaObject::invokeMethod(worker_, "initConnection", Qt::QueuedConnection, Q_ARG(vsc::ConnectionParameters, params));
}

void MainController::endSession() {
    if (workerThread_) {
        workerThread_->quit();
        workerThread_->wait(3000);
        worker_ = nullptr;
    }

    if (workerThread_) {
        delete workerThread_;
        workerThread_ = nullptr;
    }

    tablesModel_->clearStrings();
    tableModel_->clearTable();
    consoleModel_->clearTable();
    filtersModel_->clearAll();
    columns_.clear();

    emit columnsChanged();

    setCurrentTable(QString());
    setSearchText(QString());
    currentPage_ = 0;
    totalRows_ = 0;

    emit pageInfoChanged();

    setBusy(false);
    pending_.clear();
}

void MainController::refreshTables() {
    if (!worker_ || !workerThread_ || !workerThread_->isRunning())
        return;

    statusText_ = tr("Refreshing table list...");

    emit statusChanged();

    QMetaObject::invokeMethod(worker_, "loadTables", Qt::QueuedConnection);
}

void MainController::selectTable(const QString& name)
{
    if (name.isEmpty())
        return;

    setCurrentTable(name);
    setSearchText(QString());

    filtersModel_->clearAll();
    currentPage_ = 0;

    emit pageInfoChanged();

    reloadCurrentPage();
    const quint64 id = startRequest(LoadPk, name);

    QMetaObject::invokeMethod(worker_, "getColumns", Qt::QueuedConnection, Q_ARG(quint64, id), Q_ARG(QString, name));
}

void MainController::applySearch() {
    currentPage_ = 0;
    emit pageInfoChanged();
    reloadCurrentPage();
}

void MainController::addFilter() {
    filtersModel_->addRow();
}

void MainController::removeFilter(int row) {
    filtersModel_->removeRow(row);
}

void MainController::setFilterColumn(int r, const QString& c) {
    filtersModel_->setColumn(r, c);
}

void MainController::setFilterOp(int r, const QString& o) {
    filtersModel_->setOp(r, o);
}

void MainController::setFilterValue(int r, const QString& v) {
    filtersModel_->setValue(r, v);
}

void MainController::applyFilters() {
    currentPage_ = 0;
    emit pageInfoChanged();
    reloadCurrentPage();
}

void MainController::flushFilters() {
    applyFilters();
}

void MainController::onSessionOpened() {
    statusText_ = tr("Connection opened. Loading tables...");

    emit statusChanged();
    emit sessionOpened();

    setBusy(false);
}

void MainController::prevPage() {
    if (canPrev()) {
        currentPage_--;

        emit pageInfoChanged();

        reloadCurrentPage();
    }
}

void MainController::nextPage() {
    if (canNext()) {
        currentPage_++;

        emit pageInfoChanged();

        reloadCurrentPage();
    }
}

void MainController::reloadCurrentPage() {
    if (currentTable_.isEmpty() || !worker_)
        return;

    setBusy(true);

    QStringList sc;

    for (const QVariant& v : std::as_const(columns_))
        sc << v.toMap().value("name").toString();

    for (auto it = pending_.begin(); it != pending_.end();) {
        if (it->kind == SelectPage)
            it = pending_.erase(it);
        else
            ++it;
    }
    const quint64 id = startRequest(SelectPage, currentTable_);

    QMetaObject::invokeMethod(worker_, "selectTable", Qt::QueuedConnection,
                              Q_ARG(quint64, id), Q_ARG(QString, currentTable_), Q_ARG(FilterList, filtersModel_->collect()),
                              Q_ARG(int, pageSize_), Q_ARG(int, currentPage_ * pageSize_), Q_ARG(QString, searchText_), Q_ARG(QStringList, sc));
}

void MainController::requestCreateTable() {
    const quint64 id = startRequest(CreateTable);

    QMetaObject::invokeMethod(worker_, "getTypesDb", Qt::QueuedConnection, Q_ARG(quint64, id));
}
void MainController::requestAddColumn(const QString& colName) {
    pendingColumnName_ = colName;

    const quint64 id = startRequest(AddColumn);

    QMetaObject::invokeMethod(worker_, "getTypesDb", Qt::QueuedConnection, Q_ARG(quint64, id));
}
void MainController::requestAddRow() {
    if (currentTable_.isEmpty()) {
        emit showError(tr("No table selected"));
        return;
    }

    const quint64 id = startRequest(AddRow, currentTable_);

    QMetaObject::invokeMethod(worker_, "getColumns", Qt::QueuedConnection, Q_ARG(quint64, id), Q_ARG(QString, currentTable_));
}
void MainController::requestMergeTables(const QStringList& names) {
    if (names.size() < 2) {
        emit showError(tr("Cannot merge fewer than 2 tables"));
        return;
    }

    const quint64 id = startRequest(MergeTables, QString(), names);

    for (const QString& n : names)
        QMetaObject::invokeMethod(worker_, "getColumns", Qt::QueuedConnection, Q_ARG(quint64, id), Q_ARG(QString, n));
}
void MainController::renameTable(const QString& o, const QString& n) {
    if (!worker_)
        return;

    QMetaObject::invokeMethod(worker_, "renameTable", Qt::QueuedConnection, Q_ARG(QString, o), Q_ARG(QString, n));
}
void MainController::dropTable(const QString& name) {
    if (!worker_)
        return;

    QMetaObject::invokeMethod(worker_, "dropTable", Qt::QueuedConnection, Q_ARG(QString, name));
}

void MainController::updateCellRequested(int row, int col) {
    if (tableModel_->pkColumn() < 0) {
        emit showError(tr("Editing and deletion require a single-column primary key"));
        return;
    }

    if (col == tableModel_->pkColumn()) {
        emit showError(tr("Cannot modify the ID"));
        return;
    }

    const QString colName = tableModel_->columnNameAt(col);
    const QString old     = tableModel_->displayAt(row, col);
    const QVariant id     = tableModel_->rowIdAt(row);
    const quint64 rid     = startRequest(AddRow, currentTable_, {}, { {"rowId",id}, {"col",colName}, {"old",old} });

    emit askInput(tr("New value"), tr("Input"), old, (int)rid);
}

void MainController::deleteSelectedRowsRequested() {
    if (tableModel_->pkColumn() < 0) {
        emit showError(tr("Editing and deletion require a single-column primary key"));
        return;
    }

    const QVariantList ids = tableModel_->selectedRowIds();

    if (ids.isEmpty()) {
        emit showError(tr("No row selected for deletion"));
        return;
    }

    const quint64 rid = startRequest(AddRow, currentTable_, {}, { {"ids",QVariant(ids)}, {"idColumn",pkName()} });

    emit askConfirm(tr("Confirm deletion"), tr("Delete the selected row(s)?"), (int)rid);
}

void MainController::confirmResult(int requestId, bool accepted) {
    const quint64 id = (quint64)requestId; auto it = pending_.find(id);

    if (it == pending_.end())
        return;

    PendingReq r = it.value(); pending_.erase(it);

    if (r.kind == AddRow && r.payload.contains("ids")) {
        if (accepted && worker_) {
            if (r.table != currentTable_) {
                emit showError(tr("Table changed; select rows again before deleting"));
                return;
            }

            QMetaObject::invokeMethod(worker_, "removeRows", Qt::QueuedConnection, Q_ARG(QString, r.table)
                                      , Q_ARG(QString, r.payload.value("idColumn").toString()), Q_ARG(QVariantList, r.payload.value("ids").toList()));
        }
        else emit showInfo(tr("Operation canceled"));
    }
    else emit showInfo(tr("Operation canceled"));
}

void MainController::inputResult(int requestId, const QString& text, bool accepted) {
    const quint64 id = (quint64)requestId; auto it = pending_.find(id);
    if (it == pending_.end())
        return;

    PendingReq r = it.value(); pending_.erase(it);

    if (!accepted) { emit showInfo(tr("Operation canceled"));
        return;
    }

    if (r.kind == AddRow && r.payload.contains("col")) {
        const QString old = r.payload.value("old").toString();

        if (text == old)
            return;

        Map newVal; newVal[r.payload.value("col").toString()] = text;
        if (worker_)
            QMetaObject::invokeMethod(worker_, "updateRow", Qt::QueuedConnection, Q_ARG(QString, currentTable_)
                                      , Q_ARG(QString, pkName()), Q_ARG(QVariant, r.payload.value("rowId")), Q_ARG(Map, newVal));
    }
}

QString MainController::pkName() const {
    for (const QVariant& v : columns_) {
        const QVariantMap m = v.toMap();
        if (m.value("isPrimaryKey").toBool())
            return m.value("name").toString();
    }
    return QString();
}

void MainController::createTableFromDraft(const QVariantMap& draft) {
    const QString sql = buildCreateTableSql(draft);
    if (sql.isEmpty())
        return;

    if (worker_)
        QMetaObject::invokeMethod(worker_, "executeQuery", Qt::QueuedConnection, Q_ARG(QString, sql));
}

void MainController::mergeTablesFromDraft(const QVariantMap& draft) {
    const QString sql = buildMergeTablesSql(draft);
    if (sql.isEmpty())
        return;

    if (worker_)
        QMetaObject::invokeMethod(worker_, "executeQuery", Qt::QueuedConnection, Q_ARG(QString, sql));
}

void MainController::addRowFromDraft(const QVariantMap& values) {
    Hash h;

    for (auto it = values.constBegin(); it != values.constEnd(); ++it)
        h[it.key()] = it.value();

    if (worker_)
        QMetaObject::invokeMethod(worker_, "insertRow", Qt::QueuedConnection, Q_ARG(QString, currentTable_), Q_ARG(Hash, h));
}

void MainController::addColumnFromDraft(const QString& colName, const QString& type) {
    const QString sql = QString("ALTER TABLE %1 ADD COLUMN %2 %3").arg(TableRepository::safeName(currentTable_)
                                                                       , TableRepository::safeName(colName), type);
    if (worker_)
        QMetaObject::invokeMethod(worker_, "executeQuery", Qt::QueuedConnection, Q_ARG(QString, sql));
}

QString MainController::safeName(const QString& n) const {
    return TableRepository::safeName(n);
}

QString MainController::buildCreateTableSql(const QVariantMap& draft) const {
    const QString nameTab = draft.value("tableName").toString().trimmed();

    if (nameTab.isEmpty())
        return QString();

    auto pkType = [&](const QString& t)->QString {
        if (t == "sqlite")
            return "INTEGER PRIMARY KEY";

        if (t == "mysql")
            return "INT PRIMARY KEY AUTO_INCREMENT";

        if (t == "postgresql")
            return "SERIAL PRIMARY KEY";

        if (t == "access")
            return "COUNTER PRIMARY KEY";

        if (t == "oracle")
            return "NUMBER GENERATED ALWAYS AS IDENTITY PRIMARY KEY";

        return QString();
    };

    QStringList cols; cols << QString("%1 %2").arg(TableRepository::safeName("id"), pkType(dbTypeCache_));

    const QVariantList cl = draft.value("columns").toList();

    for (const QVariant& cv : cl) {
        const QVariantMap c = cv.toMap();
        const QString nm = c.value("name").toString().trimmed();
        const QString ty = c.value("type").toString();

        if (nm.toLower() == "id" || nm.isEmpty())
            continue;

        cols << QString("%1 %2").arg(TableRepository::safeName(nm), ty);
    }
    return QString("CREATE TABLE IF NOT EXISTS %1 (%2);").arg(TableRepository::safeName(nameTab), cols.join(", "));
}

QString MainController::buildMergeTablesSql(const QVariantMap& draft) const {
    const QString nameTab = draft.value("tableName").toString().trimmed();

    if (nameTab.isEmpty())
        return QString();

    const QString join = draft.value("join").toString();
    const QVariantList tabs = draft.value("tables").toList();

    if (tabs.size() < 2)
        return QString();

    QStringList selectCols;
    for (const QVariant& tv : tabs) {
        const QVariantMap t = tv.toMap();
        const QString al = t.value("alias").toString();
        const QVariantList cs = t.value("columns").toList();

        for (const QVariant& cv : cs)
            selectCols << al + "." + TableRepository::safeName(cv.toString());
    }

    if (selectCols.isEmpty())
        return QString();

    const QVariantMap first = tabs.first().toMap();
    QString from = "FROM " + TableRepository::safeName(first.value("table").toString()) + " " + first.value("alias").toString();
    QStringList avail; avail << first.value("alias").toString();

    for (int i = 1; i < tabs.size(); ++i) {
        const QVariantMap t = tabs[i].toMap();
        const QString al = t.value("alias").toString();
        from += " " + join + " JOIN " + TableRepository::safeName(t.value("table").toString()) + " " + al;

        QStringList cond;
        const QVariantList ons = draft.value("conditions").toList();

        for (const QVariant& ov : ons) {
            const QVariantMap o = ov.toMap();
            const QString l = o.value("leftTable").toString()
                , r = o.value("rightTable").toString()
                , lc = o.value("leftCol").toString()
                , rc = o.value("rightCol").toString()
                , op = o.value("op").toString();

            if (lc.isEmpty() || rc.isEmpty())
                continue;

            QString second;
            if (l == al)
                second = r;
            else if (r == al)
                second = l;
            else continue;

            if (!avail.contains(second))
                continue;

            if (QStringList({ "=","<>","<",">","<=",">=" }).contains(op))
                cond << l + "." + TableRepository::safeName(lc) + " " + op + " " + r + "." + TableRepository::safeName(rc);
        }
        if (cond.isEmpty())
            return QString{}; from += " ON (" + cond.join(" AND ") + ")";
        avail << al;
    }
    return QString("CREATE TABLE %1 AS SELECT %2 %3").arg(TableRepository::safeName(nameTab), selectCols.join(", "), from);
}

void MainController::loadNote() {
    QSettings s(notePath_, QSettings::IniFormat);

    noteText_ = s.value("notepad/text", "").toString();
    noteFont_ = s.value("notepad/font", fonts_.value(0)).toString();
    noteSize_ = s.value("notepad/size", 12).toInt();
    noteDirty_ = false;

    emit noteTextChanged();
    emit noteFontChanged();
    emit noteSizeChanged();
    emit noteDirtyChanged();
}

void MainController::setUserNoteText(const QString& t) {
    if (noteText_ == t)
        return;

    noteText_ = t;
    noteDirty_ = true;

    emit noteTextChanged();
    emit noteDirtyChanged();

    noteTimer_->start();
}

void MainController::setUserNoteFont(const QString& f) {
    if (noteFont_ == f)
        return;

    noteFont_ = f;
    noteDirty_ = true;

    emit noteFontChanged();
    emit noteDirtyChanged();

    noteTimer_->start();
}

void MainController::saveNote() {
    QSettings s(notePath_, QSettings::IniFormat);

    s.setValue("notepad/text", noteText_);
    s.setValue("notepad/font", noteFont_);
    s.setValue("notepad/size", noteSize_);

    s.sync();

    if (noteDirty_) {
        noteDirty_ = false;

        emit noteDirtyChanged();
    }
}

void MainController::onTablesLoaded(const QStringList& tables) {
    tablesModel_->setStrings(tables);
    statusText_ = tr("Tables loaded: ") + QString::number(tables.size());

    emit statusChanged();

    setBusy(false);
    if (!currentTable_.isEmpty() && !tables.contains(currentTable_))
        setCurrentTable(QString());
}

void MainController::onTablesError(const QString& error)
{
    errorMessage_ = error;
    emit errorChanged();
    statusText_ = errorMessage_;
    emit statusChanged();
}

void MainController::onSelectFinished(quint64 requestId, const QList<QList<QVariant>>& data, const QStringList& headers, int totalRows) {
    auto it = pending_.find(requestId);

    if (it == pending_.end() || it->kind != SelectPage || it->table != currentTable_)
        return;

    pending_.erase(it);
    totalRows_ = totalRows;
    emit pageInfoChanged();

    tableModel_->setTable(headers, data);
    setBusy(false);
}

void MainController::onSelectError(quint64 requestId, const QString& error) {
    auto it = pending_.find(requestId);

    if (it == pending_.end() || it->kind != SelectPage)
        return;

    const auto match = it->table != currentTable_;
    pending_.erase(it);

    if (match)
        return;

    else {
        errorMessage_ = error;
        emit errorChanged();
        setBusy(false);
    }
}

void MainController::onTableDropped(const QString& table)
{
    if(table != currentTable_)
        refreshTables();
    else {
        setCurrentTable(QString());
        tableModel_->clearTable();
        columns_.clear();

        emit columnsChanged();

        filtersModel_->clearAll();
        filtersModel_->setColumnNames({});
        setSearchText(QString());
        currentPage_ = 0;
        totalRows_ = 0;

        emit pageInfoChanged();
        refreshTables();
    }
}

void MainController::onTableRenamed(const QString& oldName, const QString& newName)
{
    if(currentTable_ != oldName)
        refreshTables();
    else {
        tableModel_->clearTable();
        columns_.clear();

        emit columnsChanged();

        selectTable(newName);
        refreshTables();
    }
}

void MainController::onColumnsError(quint64 requestId, const QString& error)
{
    auto it = pending_.find(requestId);

    if (it == pending_.end())
        return;

    PendingReq r = it.value();

    if (r.kind == LoadPk || r.kind == RefreshColumnsAfterDdl || r.kind == MergeTables || r.kind == AddRow) {
        pending_.erase(it);
        if ((r.kind == LoadPk || r.kind == RefreshColumnsAfterDdl) && r.table != currentTable_)
            return;
        else {
            errorMessage_ = error;
            emit errorChanged();
        }
    }
}

void MainController::onColumnsLoaded(quint64 requestId, const QString& tableName, const QList<TableRepository::ColumnInfo>& cols) {
    auto it = pending_.find(requestId);

    if (it == pending_.end())
        return;

    PendingReq r = it.value();

    if (r.kind == LoadPk || r.kind == RefreshColumnsAfterDdl) {
        if (tableName == currentTable_) {
            columns_.clear();
            for (const auto& c : cols)
                columns_ << QVariantMap{ {"name",c.name}
                                        ,{"type",c.type}
                                        ,{"isNullable",c.isNullable}
                                        ,{"isPrimaryKey",c.isPrimaryKey}
                };

            int pk = -1;
            int pkCount = 0;

            for (int i = 0; i < cols.size(); ++i) {
                if (cols[i].isPrimaryKey) {
                    pk = i;
                    ++pkCount;
                }
            }

            if (pkCount != 1)
                pk = -1;

            tableModel_->setColumnsMeta(columns_, pk);

            filtersModel_->setColumnNames([&] {
                QStringList names;
                for (const auto& c : cols)
                    names << c.name;
                return names;
            }());

            emit columnsChanged();
        }

        const bool needReload = r.kind == RefreshColumnsAfterDdl && tableName == currentTable_;
        pending_.erase(it);

        if (needReload && !filterTimer_->isActive())
            reloadCurrentPage();

        return;
    }

    if (r.kind == AddRow) {
        pending_.erase(it);

        QVariantList cl;

        for (const auto& c : cols)
            cl << QVariantMap{ {"name",c.name}
                ,{"type",c.type}
                ,{"isNullable",c.isNullable}
                ,{"isPrimaryKey",c.isPrimaryKey}
            };

        emit openAddRowDialog(cl);
        return;
    }

    if (r.kind == MergeTables) {
        QVariantMap per = r.collected;

        per[tableName] = [&] {
            QVariantList l;

            for (const auto& c : cols)
                l << QVariantMap{ {"name",c.name},{"type",c.type} };
            return QVariant(l); }();

        it.value().collected = per;
        if (per.size() == r.expected.size()) {
            pending_.erase(it);

            emit openMergeDialog(per);
        }
        return;
    }
    pending_.erase(it);
}

void MainController::onTypesDbLoaded(quint64 requestId, const QStringList& types) {
    types_ = types;

    emit typesChanged();

    auto it = pending_.find(requestId);
    if (it == pending_.end())
        return;

    PendingReq r = it.value();
    pending_.erase(it);

    if (r.kind == CreateTable)
        emit openCreateDialog(types);

    else if (r.kind == AddColumn)
        emit openAddColDialog(types);
}

void MainController::onOperationCompleted(bool success, const QString& message) {
    if (!success) {
        errorMessage_ = message;
        emit errorChanged();
        emit showError(message);
        return;
    }

    statusText_ = message;

    emit statusChanged();

    refreshTables();

    if (!currentTable_.isEmpty()) {
        const quint64 id = startRequest(RefreshColumnsAfterDdl, currentTable_);

        QMetaObject::invokeMethod(worker_, "getColumns", Qt::QueuedConnection, Q_ARG(quint64, id), Q_ARG(QString, currentTable_));
    }
}

void MainController::onWorkerError(const QString& error) {
    errorMessage_ = error;

    emit errorChanged();

    setBusy(false);

    emit sessionFailed(error);
}

void MainController::onQueryRowsReady(quint64 requestId, const QStringList& headers, const QList<QList<QVariant>>& data)
{
    auto it = pending_.find(requestId);

    if (it == pending_.end() || it->kind != ConsoleQuery)
        return;

    pending_.erase(it);
    consoleModel_->setTable(headers, data);
    setBusy(false);
}

void MainController::onQueryAffected(quint64 requestId, qint64 affectedRows)
{
    auto it = pending_.find(requestId);

    if (it == pending_.end() || it->kind != ConsoleQuery) {
        pending_.erase(it);
        return;
    }
}

void MainController::onQueryFinished(quint64 requestId)
{
    auto it = pending_.find(requestId);

    if (it == pending_.end() || it->kind != ConsoleQuery)
        return;

    pending_.erase(it);

}

void MainController::onQueryError(quint64 requestId, const QString& error)
{
    auto it = pending_.find(requestId);

    if (it == pending_.end() || it->kind != ConsoleQuery)
        return;

    pending_.erase(it);

    emit onQueryError(requestId, error);
}


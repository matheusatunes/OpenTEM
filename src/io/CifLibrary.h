#pragma once
// Permanent local library of crystal structures (CIF files) used for SAED indexing.
// Every CIF the user imports — downloaded from COD or loaded from disk — is copied here,
// so it stays available offline. Files dropped into the folder by hand are picked up too.
//
// Folder: <AppData>/cif  (e.g. ~/.local/share/OpenTEM/OpenTEM/cif), index: library.json
#include "core/Crystal.h"
#include <QDateTime>
#include <QList>
#include <QStringList>
#include <QString>

class CifLibrary {
public:
    struct Entry {
        QString key;      // file name without ".cif", e.g. "COD_4313210" or "Al_4313210_1a2b3c4d"
        QString source;   // "COD 4313210" or the original file name
        QString origin;   // original path (for files loaded from disk)
        QString name, formula, spaceGroup;
        double a = 0, b = 0, c = 0, alpha = 90, beta = 90, gamma = 90;
        QDateTime added, lastUsed;
        int uses = 0;
        QStringList tags;  // packs this phase belongs to
        QString cell() const;  // "a=4.0499 Å" / "a=3.03 c=3.23 Å"
    };

    static CifLibrary& instance();
    QString dir() const { return m_dir; }
    const QList<Entry>& entries();  // most recently used first
    const Entry* find(const QString& key);
    QString keyForCod(const QString& codId) const { return "COD_" + codId; }

    // Store a CIF (if not already there, by content) and return its key; "" on failure.
    QString store(const QByteArray& cif, const Cryst::Crystal& c, const QString& source, const QString& origin = QString(),
                  const QString& preferredKey = QString());
    // Read + parse a stored CIF.
    std::optional<Cryst::Crystal> load(const QString& key, QString* err = nullptr);
    void touch(const QString& key);  // used now: bump the use count / date
    bool remove(const QString& key);
    // Text / formula / element search over name, formula, space group and source.
    // Formulas match regardless of element order ("TiB2" = "B2 Ti"); "Ti B" = contains both elements.
    QList<Entry> search(const QString& query);
    void rescan();  // pick up CIFs added to the folder by hand
    void addTag(const QString& key, const QString& tag);

    // ---- phase packs: named sets of phases for a material system (built-in or your own)
    struct PackPhase {
        QString key;    // library key (e.g. COD_4505482)
        QString cod;    // COD ID if known
        QString label;  // display name, e.g. "LiCoO2 (LCO)"
        QString group;  // e.g. "Cathode"
        QString file;    // built-in packs: CIF file in the pack folder (default "<cod>.cif")
        QString source;  // shown as the library source (default "COD <cod>")
    };
    struct Pack {
        QString id;  // folder (built-in) or file name (user)
        QString name, description;
        bool builtin = false;
        QList<PackPhase> phases;
        int installed = 0;  // phases present in the library
    };
    QList<Pack> packs();
    // Copy a pack's phases into the library (built-in packs ship their CIFs: no internet needed).
    // Returns the library keys; `missing` lists phases that could not be installed (user packs whose CIF is gone).
    QStringList installPack(const Pack& p, QStringList* missing = nullptr);
    bool savePack(const QString& name, const QString& description, const QList<PackPhase>& phases, QString* err = nullptr);
    bool deletePack(const Pack& p);

private:
    CifLibrary();
    void loadIndex();
    void saveIndex();
    void sort();
    QString m_dir;
    QList<Entry> m_entries;
    bool m_scanned = false;
};

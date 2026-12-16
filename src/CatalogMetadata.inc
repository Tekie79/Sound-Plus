// Catalog private implementation. Called on a worker-owned SQLite connection.
namespace
{
using juce::String;
using juce::var;
var metaObject()
{
    return var(new juce::DynamicObject);
}
String metaJson(const var &v)
{
    return juce::JSON::toString(v, true);
}
void metaRequire(bool ok, const String &why)
{
    if (!ok)
        throw std::runtime_error(why.toStdString());
}
void setMeta(var &v, const String &k, const var &x)
{
    v.getDynamicObject()->setProperty(k, x);
}
void ensureMeta(sqlite3 *db, const String &id)
{
    Statement insert(db, "INSERT OR IGNORE INTO metadata_assets(id) VALUES(?)");
    insert.bind(1, id);
    insert.step();
}
String mediaDigest(const Asset &a)
{
    FileStamp stamp;
    juce::File file(a.path);
    auto exact = [&]
    {
        return fileStamp(file, stamp) && stamp.size == a.size && stamp.modified == a.modified &&
               stamp.inode == a.inode;
    };
    metaRequire(exact(), "Online, unchanged media required for manifest exchange");
    auto in = file.createInputStream();
    metaRequire(in != nullptr, "Cannot open source");
    auto hash = juce::SHA256(*in).toHexString();
    metaRequire(exact(), "Source changed while verifying manifest");
    return hash;
}
} // namespace
juce::var Catalog::describeMetadata(const String &id)
{
    auto result = metaObject(), fields = metaObject(), origin = metaObject();
    setMeta(result, "fields", fields);
    setMeta(result, "origins", origin);
    auto attributes = metaObject();
    setMeta(result, "attributes", attributes);
    if (auto features = featuresFor(id); features.isObject())
        setMeta(result, "features", features);
    if (!metadataSchema)
        return result;
    Statement s(db, "SELECT derived,embedded,overrides,provider,review,rejected,revision,(SELECT revision "
                    "FROM assets WHERE id=metadata_assets.id) FROM metadata_assets WHERE id=?");
    s.bind(1, id);
    if (!s.step())
        return result;
    for (int i = 0; i < 3; ++i)
    {
        auto source = juce::JSON::parse(s.str(i));
        if (auto *o = source.getDynamicObject())
            for (auto &p : o->getProperties())
            {
                if (p.name.toString() == "raw")
                {
                    setMeta(result, "raw", p.value);
                    continue;
                }
                auto attr = metaObject();
                setMeta(attr, "source", i == 0 ? "ucs-8.2.1" : i == 1 ? "embedded" : "user");
                setMeta(attr, "lockedByUser", i == 2);
                setMeta(attr, "confidence", juce::var());
                setMeta(attr, "revision", (juce::int64)s.integer(6));
                setMeta(attributes, p.name.toString(), attr);
                setMeta(fields, p.name.toString(), p.value);
                setMeta(origin, p.name.toString(), i == 0 ? "ucs-8.2.1" : i == 1 ? "embedded" : "user");
            }
    }
    setMeta(result, "overrides", juce::JSON::parse(s.str(2)));
    setMeta(result, "provider", juce::JSON::parse(s.str(3)));
    setMeta(result, "review", s.integer(4) != 0);
    setMeta(result, "providerCurrent",
            result["provider"].hasProperty("sourceRevision") &&
                (juce::int64)result["provider"]["sourceRevision"] == s.integer(7));
    setMeta(result, "rejected", s.str(5));
    setMeta(result, "revision", (juce::int64)s.integer(6));
    return result;
}
void Catalog::indexMetadata(const Asset &a)
{
    auto m = describeMetadata(a.id);
    juce::StringArray terms;
    Statement clear(db, "DELETE FROM metadata_fields WHERE asset=?");
    clear.bind(1, a.id);
    clear.step();
    for (auto key : editableMetadataKeys())
    {
        auto value = m["fields"][juce::Identifier(key)].toString();
        if (value.isEmpty())
            continue;
        Statement ins(db, "INSERT INTO metadata_fields VALUES(?,?,?)");
        ins.bind(1, a.id);
        ins.bind(2, key);
        ins.bind(3, value);
        ins.step();
        terms.add(value);
    }
    terms.add(m["fields"]["aliases"].toString());
    if ((bool)m["providerCurrent"])
        for (auto key : {"provider", "model", "prompt"})
            terms.add(m["provider"][key].toString());
    if (auto *raw = m["raw"].getDynamicObject())
        for (auto &p : raw->getProperties())
            terms.add(p.value.toString());
    {
        // M13: measured-property words and the audio caption are plain-search terms.
        Statement words(db, "SELECT attack,tail,tonal,loopable,caption,lufs IS NULL FROM acoustic_features f JOIN "
                            "assets a ON a.id=f.asset AND a.revision=f.revision WHERE f.asset=? AND f.error=''");
        words.bind(1, a.id);
        if (words.step())
        {
            if (words.integer(5) != 0)
                terms.add("silent");
            else
            {
                terms.add(words.str(0) + " attack");
                terms.add(words.str(1) == "none" ? juce::String("no tail") : words.str(1) + " tail");
                terms.add(words.str(2));
                if (words.integer(3) != 0)
                    terms.add("loopable loop");
            }
            if (!words.str(4).startsWith("(")) // "(no clear description)" marks done, not searchable words.
                terms.add(words.str(4));
        }
    }
    Statement f(db, "INSERT OR REPLACE INTO metadata_fts(rowid,terms) SELECT rowid,? FROM assets WHERE id=?");
    f.bind(1, terms.joinIntoString(" "));
    f.bind(2, a.id);
    f.step();
}
void Catalog::snapshotMetadata(const Asset &a, const var &embedded)
{
    ensureMeta(db, a.id);
    Statement update(db, "UPDATE metadata_assets SET review=CASE WHEN revision<>0 AND revision<>? THEN 1 "
                         "ELSE review END, revision=?,embedded=?,derived=? WHERE id=? AND EXISTS(SELECT 1 "
                         "FROM assets WHERE id=? AND revision=?)");
    update.bind(1, a.revision);
    update.bind(2, a.revision);
    update.bind(3, metaJson(embedded));
    update.bind(4, metaJson(namedFields(a.name)));
    update.bind(5, a.id);
    update.bind(6, a.id);
    update.bind(7, a.revision);
    update.step();
    if (sqlite3_changes(db) == 0)
        return;
    indexMetadata(a);
    Statement remove(db, "DELETE FROM metadata_backfill WHERE id=?");
    remove.bind(1, a.id);
    remove.step();
}
void Catalog::providerMetadata(const Asset &a, const var &receipt)
{
    if (!receipt.isObject())
        return;
    metaRequire(receipt["provider"].toString().isNotEmpty() && receipt["sha256"].toString() == mediaDigest(a),
                "Provider receipt does not match indexed WAV");
    auto pinned = receipt.clone();
    setMeta(pinned, "sourceRevision", (juce::int64)a.revision);
    begin();
    try
    {
        ensureMeta(db, a.id);
        auto current = describeMetadata(a.id)["provider"];
        metaRequire(!current.hasProperty("provider") || metaJson(current) == metaJson(pinned),
                    "Provider provenance is immutable");
        Statement s(db, "UPDATE metadata_assets SET provider=? WHERE id=?");
        s.bind(1, metaJson(pinned));
        s.bind(2, a.id);
        s.step();
        indexMetadata(a);
        commit();
    }
    catch (...)
    {
        rollback();
        throw;
    }
}
String Catalog::metadataWhere(const String &q, const String &root)
{
    String sql = root.isEmpty() ? "1" : "a.root_id=" + quoted(root);
    juce::StringArray words;
    auto contains = [&](const String &word)
    {
        return "a.rowid IN(SELECT rowid FROM metadata_fts WHERE metadata_fts MATCH " +
               quoted(matchText(word)) + ")";
    };
    for (auto token : juce::StringArray::fromTokens(q, " \t", "\""))
    {
        auto k = token.upToFirstOccurrenceOf(":", false, false).toLowerCase();
        auto value = token.fromFirstOccurrenceOf(":", false, false).unquoted().trim();
        if (!token.containsChar(':'))
        {
            words.add(token);
            continue;
        }
        if (k == "tag")
            k = "tags";
        if (value.isEmpty())
        {
            sql += " AND 0";
            continue;
        }
        if (k == "meta")
            sql += " AND " + contains(value);
        else if (k == "path")
            sql += " AND a.rowid IN(SELECT rowid FROM names WHERE names MATCH " +
                   quoted("relative : (" + matchText(value) + ")") + ")";
        else if (k == "type")
            sql += " AND lower(substr(a.name,-" + String(value.length() + 1) +
                   "))=" + quoted("." + value.toLowerCase());
        else if (k == "min" || k == "max" || k == "under" || k == "over" || k == "channels")
        {
            if (value.length() > 24 || !value.containsOnly("0123456789.") || value.containsOnly(".") ||
                value.fromFirstOccurrenceOf(".", false, false).containsChar('.') ||
                (k == "channels" && value.containsChar('.')))
            {
                sql += " AND 0";
                continue;
            }
            // The number is restricted to decimal digits and one dot above. Compare sample
            // counts at source rate, without rounding short sounds to displayed milliseconds.
            if (k == "channels")
                sql += " AND a.channels=" + value;
            else
                sql += " AND a.sample_rate>0 AND a.samples>0 AND a.samples" +
                       String(k == "min" ? ">=" : k == "max" ? "<=" : k == "under" ? "<" : ">") +
                       "(" + value + "*a.sample_rate)";
        }
        else if (k == "generated" || k == "review")
            sql += " AND " + String(value == "0" || value.equalsIgnoreCase("false") ? "NOT " : "") +
                   "EXISTS(SELECT 1 FROM metadata_assets z WHERE z.id=a.id AND " +
                   String(k == "review" ? "z.review=1"
                                        : "json_extract(z.provider,'$.sourceRevision')=a.revision") +
                   ")";
        else if (k == "lufs" || k == "peak" || k == "lra")
        {
            // lufs:<-20  lufs:>-30  peak:>-1  lra:<6  (measured; unmeasured recordings never match)
            const auto op = value.substring(0, 1);
            const auto number = value.substring(1).trim();
            if ((op != "<" && op != ">") || !number.containsOnly("-0123456789.") || number.isEmpty())
            {
                sql += " AND 0";
                continue;
            }
            const auto column = k == "lufs" ? "f.lufs" : k == "peak" ? "f.true_peak" : "f.lra";
            sql += " AND EXISTS(SELECT 1 FROM acoustic_features f WHERE f.asset=a.id AND f.revision=a.revision AND " +
                   String(column) + op + String(number.getDoubleValue(), 3) + ")";
        }
        else if (k == "attack" || k == "tail" || k == "tonal" || k == "loop")
        {
            auto v = value.toLowerCase();
            const bool known = (k == "attack" && (v == "hard" || v == "medium" || v == "soft")) ||
                               (k == "tail" && (v == "none" || v == "short" || v == "long")) ||
                               (k == "tonal" && (v == "tonal" || v == "mixed" || v == "noisy" || v == "yes" || v == "no")) ||
                               (k == "loop" && (v == "yes" || v == "no"));
            if (!known)
            {
                sql += " AND 0";
                continue;
            }
            String test = k == "loop"    ? String("f.loopable=") + (v == "yes" ? "1" : "0")
                          : k == "tonal" ? (v == "yes" ? String("f.tonal='tonal'")
                                            : v == "no" ? String("f.tonal='noisy'")
                                                        : "f.tonal=" + quoted(v))
                                         : "f." + k + "=" + quoted(v);
            sql += " AND EXISTS(SELECT 1 FROM acoustic_features f WHERE f.asset=a.id AND f.revision=a.revision AND " +
                   test + ")";
        }
        else if (k == "duplicates")
        {
            // duplicates:exact — every recording whose audio (PCM digest) appears more than once.
            if (value.toLowerCase() != "exact")
            {
                sql += " AND 0";
                continue;
            }
            sql += " AND EXISTS(SELECT 1 FROM acoustic_features f WHERE f.asset=a.id AND f.revision=a.revision AND "
                   "f.pcm_digest LIKE 'pcm2:%' AND (SELECT count(*) FROM acoustic_features g JOIN assets ga ON "
                   "ga.id=g.asset AND ga.revision=g.revision WHERE g.pcm_digest=f.pcm_digest)>1)";
        }
        else if (k == "status")
        {
            // Triage view: "attention" collects everything a user must act on.
            auto v = value.toLowerCase();
            sql += v == "attention" ? " AND (a.state='failed' OR a.online=0)"
                   : v == "failed"  ? " AND a.state='failed'"
                   : v == "offline" ? " AND a.online=0"
                   : v == "ready"   ? " AND a.state='ready' AND a.online=1"
                                    : " AND 0";
        }
        else if (k == "favorite")
            sql += " AND " + String(value == "0" || value.equalsIgnoreCase("false") ? "NOT " : "") +
                   "EXISTS(SELECT 1 FROM library_refs lr2 WHERE lr2.asset=a.id AND lr2.favorite=1)";
        else if (k == "missing" && editableMetadataKeys().contains(value.toLowerCase()))
            sql += " AND NOT EXISTS(SELECT 1 FROM metadata_fields f WHERE f.asset=a.id AND f.field=" +
                   quoted(value.toLowerCase()) + ")";
        else if (editableMetadataKeys().contains(k))
        {
            if (k == "keywords" || k == "tags")
                sql += " AND a.id IN(SELECT asset FROM metadata_fields WHERE field=" + quoted(k) +
                       " AND instr(','||lower(replace(value,', ',','))||','," +
                       quoted("," + value.toLowerCase() + ",") + ")>0)";
            else if (k == "category" || k == "subcategory" || k == "catid")
                sql += " AND a.id IN(SELECT asset FROM metadata_fields WHERE field=" + quoted(k) +
                       " AND value IN(" + quoted(value) +
                       ", (SELECT value FROM metadata_aliases WHERE field=" + quoted(k) +
                       " AND alias=" + quoted(value) + ")))";
            else
                sql += " AND a.id IN(SELECT asset FROM metadata_fields WHERE field=" + quoted(k) +
                       " AND value=" + quoted(value) + " COLLATE NOCASE)";
        }
        else
            words.add(token);
    }
    if (!words.isEmpty())
    {
        auto text = words.joinIntoString(" ");
        sql += " AND (" + contains(text) + " OR a.rowid IN(SELECT rowid FROM names WHERE names MATCH " +
               quoted(nameMatch(text, {})) + "))";
    }
    return sql;
}
namespace
{
void storeOverrides(sqlite3 *db, const String &id, const var &tags)
{
    ensureMeta(db, id);
    Statement s(db, "UPDATE metadata_assets SET overrides=? WHERE id=?");
    s.bind(1, metaJson(tags));
    s.bind(2, id);
    s.step();
}
void saveChanges(sqlite3 *db, const juce::Array<var> &rows)
{
    if (rows.isEmpty())
        return;
    auto log = metaJson(rows);
    metaRequire(log.getNumBytesAsUTF8() <= 8 * 1024 * 1024, "Metadata undo step too large");
    Statement redo(db, "DELETE FROM metadata_history WHERE applied=0");
    redo.step();
    Statement s(db, "INSERT INTO metadata_history(rows,applied) VALUES(?,1)");
    s.bind(1, log);
    s.step();
    Statement limit(db, "DELETE FROM metadata_history WHERE seq<(SELECT MAX(seq)-31 FROM metadata_history)");
    limit.step();
}
void setDismissed(sqlite3 *db, const String &id, int64_t rev, const String &policy, const String &name,
                  bool dismissed)
{
    Statement s(
        db, dismissed
                ? "INSERT OR IGNORE INTO acoustic_rejections VALUES(?,?,?,?)"
                : "DELETE FROM acoustic_rejections WHERE asset=? AND revision=? AND policy=? AND category=?");
    s.bind(1, id);
    s.bind(2, rev);
    s.bind(3, policy);
    s.bind(4, name);
    s.step();
}
var changeRow(const Asset &a, var before, var after)
{
    auto r = metaObject();
    setMeta(r, "id", a.id);
    setMeta(r, "before", before);
    setMeta(r, "after", after);
    return r;
}
} // namespace
void Catalog::editMetadata(const CollectionEdit &edit)
{
    begin();
    try
    {
        if (edit.action == "meta-alias")
        {
            auto alias = edit.parent.trim();
            auto key = edit.id;
            metaRequire((key == "category" || key == "subcategory" || key == "catid") && alias.isNotEmpty() &&
                            alias.length() <= 128 && edit.name.length() <= 128,
                        "Choose a category, subcategory or CatID and enter an alias");
            if (edit.name.trim().isEmpty())
            {
                Statement remove(db, "DELETE FROM metadata_aliases WHERE field=? AND alias=?");
                remove.bind(1, key);
                remove.bind(2, alias);
                remove.step();
            }
            else
            {
                Statement add(db, "INSERT OR REPLACE INTO metadata_aliases(field,alias,value) VALUES(?,?,?)");
                add.bind(1, key);
                add.bind(2, alias);
                add.bind(3, edit.name.trim());
                add.step();
            }
        }
        else if (edit.action == "meta-undo" || edit.action == "meta-redo")
        {
            bool undo = edit.action == "meta-undo";
            Statement h(
                db, undo ? "SELECT seq,rows FROM metadata_history WHERE applied=1 ORDER BY seq DESC LIMIT 1"
                         : "SELECT seq,rows FROM metadata_history WHERE applied=0 ORDER BY seq LIMIT 1");
            if (h.step())
            {
                auto changes = juce::JSON::parse(h.str(1));
                for (auto &r : *changes.getArray())
                {
                    auto a = asset(r["id"]);
                    if (r.hasProperty("acousticPolicy"))
                    {
                        metaRequire(a.revision == (int64_t)r["revision"], "Reviewed source revision changed");
                        setDismissed(db, a.id, a.revision, r["acousticPolicy"], r["category"], !undo);
                        continue;
                    }
                    metaRequire(a.id.isNotEmpty() && metaJson(describeMetadata(a.id)["overrides"]) ==
                                                         metaJson(r[undo ? "after" : "before"]),
                                "Metadata history conflict");
                    storeOverrides(db, a.id, r[undo ? "before" : "after"]);
                    indexMetadata(a);
                }
                Statement u(db, "UPDATE metadata_history SET applied=? WHERE seq=?");
                u.bind(1, (int64_t)!undo);
                u.bind(2, h.integer(0));
                u.step();
            }
        }
        else
        {
            metaRequire(edit.items.size() <= 4096 && editableMetadataKeys().contains(edit.id) &&
                            edit.name.length() <= 4096,
                        "Invalid metadata edit");
            std::set<String> seen;
            juce::Array<var> rows;
            for (auto &item : edit.items)
            {
                auto a = asset(item.asset.id);
                metaRequire(a.id.isNotEmpty() && a.revision == item.asset.revision,
                            "Recording changed; review selection");
                if (!seen.insert(a.id).second)
                    continue;
                ensureMeta(db, a.id);
                auto m = describeMetadata(a.id);
                if (edit.action == "meta-acoustic-apply" || edit.action == "meta-acoustic-reject")
                {
                    metaRequire(edit.parent == acousticPolicy() && edit.id == "category" &&
                                    currentAcousticSource(item.asset, a) &&
                                    !m["fields"].hasProperty("category"),
                                "Source or category changed; reopen suggestions");
                    auto rejected = dismissedAcoustic(a, edit.parent);
                    metaRequire(!rejected.contains(edit.name), "Suggestion was dismissed");
                    if (edit.action == "meta-acoustic-reject")
                    {
                        auto r = metaObject();
                        setMeta(r, "id", a.id);
                        setMeta(r, "revision", (juce::int64)a.revision);
                        setMeta(r, "acousticPolicy", edit.parent);
                        setMeta(r, "category", edit.name);
                        rows.add(r);
                        setDismissed(db, a.id, a.revision, edit.parent, edit.name, true);
                        continue;
                    }
                }
                auto before = m["overrides"];
                auto after = before.clone();
                if (edit.action == "meta-review")
                {
                    Statement r(db, "UPDATE metadata_assets SET review=0 WHERE id=? AND revision=?");
                    r.bind(1, a.id);
                    r.bind(2, a.revision);
                    r.step();
                    continue;
                }
                if (edit.action == "meta-reject")
                {
                    Statement r(db, "UPDATE metadata_assets SET rejected=? WHERE id=?");
                    r.bind(1, edit.name);
                    r.bind(2, a.id);
                    r.step();
                    continue;
                }
                if (edit.action == "meta-unlock")
                    after.getDynamicObject()->removeProperty(edit.id);
                else
                    setMeta(after, edit.id, edit.name);
                if (metaJson(before) == metaJson(after))
                    continue;
                rows.add(changeRow(a, before, after));
                storeOverrides(db, a.id, after);
                indexMetadata(a);
            }
            saveChanges(db, rows);
        }
        commit();
    }
    catch (...)
    {
        rollback();
        throw;
    }
}
var Catalog::metadataManifest(const std::vector<BookmarkRequest> &selection)
{
    metaRequire(selection.size() <= 4096, "Metadata export limit");
    auto v = metaObject();
    setMeta(v, "version", 1);
    juce::Array<var> rows;
    std::set<String> ids;
    for (auto &i : selection)
    {
        auto a = asset(i.asset.id);
        metaRequire(a.id.isNotEmpty() && a.revision == i.asset.revision, "Source revision changed");
        if (!ids.insert(a.id).second)
            continue;
        auto r = metaObject();
        setMeta(r, "id", a.id);
        setMeta(r, "name", a.name);
        setMeta(r, "pathHint", a.path);
        setMeta(r, "sha256", mediaDigest(a));
        setMeta(r, "revision", (juce::int64)a.revision);
        auto m = describeMetadata(a.id);
        setMeta(r, "metadata", m);
        rows.add(r);
    }
    setMeta(v, "records", rows);
    return v;
}
void Catalog::importMetadata(const var &manifest)
{
    metaRequire((int)manifest["version"] == 1 && manifest["records"].isArray() &&
                    manifest["records"].size() <= 4096,
                "Unsupported metadata manifest");
    begin();
    try
    {
        juce::Array<var> rows;
        std::set<String> ids;
        for (auto &r : *manifest["records"].getArray())
        {
            auto a = asset(r["id"]);
            metaRequire(!a.id.isEmpty() && ids.insert(a.id).second && a.revision == (int64_t)r["revision"] &&
                            mediaDigest(a) == r["sha256"].toString(),
                        "Metadata import needs review: identity or content mismatch");
            auto incoming = r["metadata"]["overrides"];
            if (!incoming.isObject())
                continue;
            ensureMeta(db, a.id);
            auto before = describeMetadata(a.id)["overrides"], after = before.clone();
            for (auto &p : incoming.getDynamicObject()->getProperties())
            {
                auto key = p.name.toString();
                metaRequire(editableMetadataKeys().contains(key) && p.value.isString() &&
                                p.value.toString().length() <= 4096,
                            "Unknown or invalid catalog field");
                setMeta(after, key, p.value);
            }
            if (metaJson(before) != metaJson(after))
            {
                rows.add(changeRow(a, before, after));
                storeOverrides(db, a.id, after);
                indexMetadata(a);
            }
        }
        saveChanges(db, rows);
        commit();
    }
    catch (...)
    {
        rollback();
        throw;
    }
}

std::vector<StoredRegion> Catalog::acousticWindows(const Asset &a, const String &model, const String &prep,
                                                   const std::function<bool()> &cancel)
{
    std::vector<StoredRegion> out;
    Statement job(db, "SELECT 1 FROM analysis_jobs WHERE asset_id=? AND revision=? AND model=? AND "
                      "preprocessing=? AND state='complete'");
    job.bind(1, a.id);
    job.bind(2, a.revision);
    job.bind(3, model);
    job.bind(4, prep);
    if (!job.step())
        return out;
    Statement q(db, "SELECT start_sample,end_sample,vector FROM embeddings WHERE asset_id=? AND revision=? "
                    "AND model=? AND preprocessing=? AND start_sample<=? ORDER BY start_sample DESC LIMIT 1");
    q.bind(1, a.id);
    q.bind(2, a.revision);
    q.bind(3, model);
    q.bind(4, prep);
    // Indexed seeks sample the entire recording and cap both allocations and work for long files.
    for (int i = 0; i < 32 && !cancel(); ++i)
    {
        sqlite3_reset(q.s);
        q.bind(5, (int64_t)((a.samples / 31) * i + ((a.samples % 31) * i) / 31));
        if (!q.step() || sqlite3_column_bytes(q.s, 2) != 2048 ||
            (!out.empty() && out.back().first == q.integer(0)))
            continue;
        if (q.integer(0) < 0 || q.integer(1) <= q.integer(0) || q.integer(1) > a.samples)
            continue;
        StoredRegion w;
        w.asset = a.id;
        w.revision = a.revision;
        w.first = q.integer(0);
        w.last = q.integer(1);
        std::memcpy(w.vector.data(), sqlite3_column_blob(q.s, 2), sizeof(w.vector));
        out.push_back(std::move(w));
    }
    return out;
}
juce::StringArray Catalog::dismissedAcoustic(const Asset &a, const String &policy)
{
    Statement q(db, "SELECT category FROM acoustic_rejections WHERE asset=? AND revision=? AND policy=?");
    q.bind(1, a.id);
    q.bind(2, a.revision);
    q.bind(3, policy);
    juce::StringArray result;
    while (q.step())
        result.add(q.str(0));
    return result;
}
// LIB-08: back up and restore the user's organization (collections, references, favorites and
// catalog-field overrides) as a versioned JSON document. Restoring matches recordings only by exact
// catalog identity (asset id, revision and size); anything else is reported, never relinked.
var Catalog::exportOrganization()
{
    auto doc = var(new juce::DynamicObject);
    auto *o = doc.getDynamicObject();
    o->setProperty("format", "soundplus-organization");
    o->setProperty("version", 1);
    o->setProperty("created", juce::Time::getCurrentTime().toISO8601(true));
    juce::Array<var> collectionRows, referenceRows, memberRows, overrideRows;
    {
        Statement s(db, "SELECT id,parent,name,position FROM collections ORDER BY parent,position,id");
        while (s.step())
        {
            auto r = var(new juce::DynamicObject);
            r.getDynamicObject()->setProperty("id", s.str(0));
            r.getDynamicObject()->setProperty("parent", s.str(1));
            r.getDynamicObject()->setProperty("name", s.str(2));
            r.getDynamicObject()->setProperty("position", (juce::int64)s.integer(3));
            collectionRows.add(r);
        }
    }
    {
        Statement s(db, "SELECT r.id,r.asset,r.root,r.name,r.first,r.last,r.revision,r.samples,r.rate,r.snapshot,"
                        "r.catalog,r.favorite,r.recent,COALESCE(a.size,-1),COALESCE(a.relative,'') "
                        "FROM library_refs r LEFT JOIN assets a ON a.id=r.asset ORDER BY r.id");
        while (s.step())
        {
            auto r = var(new juce::DynamicObject);
            auto *p = r.getDynamicObject();
            const char *keys[]{"id", "asset", "root", "name"};
            for (int i = 0; i < 4; ++i)
                p->setProperty(keys[i], s.str(i));
            p->setProperty("first", (juce::int64)s.integer(4));
            p->setProperty("last", (juce::int64)s.integer(5));
            p->setProperty("revision", (juce::int64)s.integer(6));
            p->setProperty("samples", (juce::int64)s.integer(7));
            p->setProperty("rate", s.real(8));
            p->setProperty("snapshot", s.str(9));
            p->setProperty("catalog", s.str(10));
            p->setProperty("favorite", s.integer(11) != 0);
            p->setProperty("recent", (juce::int64)s.integer(12));
            p->setProperty("size", (juce::int64)s.integer(13));
            p->setProperty("relative", s.str(14));
            referenceRows.add(r);
        }
    }
    {
        Statement s(db, "SELECT collection,reference FROM collection_members ORDER BY collection,reference");
        while (s.step())
        {
            auto r = var(new juce::DynamicObject);
            r.getDynamicObject()->setProperty("collection", s.str(0));
            r.getDynamicObject()->setProperty("reference", s.str(1));
            memberRows.add(r);
        }
    }
    if (metadataSchema)
    {
        Statement s(db, "SELECT m.id,a.revision,a.size,a.relative,m.overrides FROM metadata_assets m JOIN assets a "
                        "ON a.id=m.id WHERE m.overrides<>'{}' ORDER BY m.id");
        while (s.step())
        {
            auto r = var(new juce::DynamicObject);
            auto *p = r.getDynamicObject();
            p->setProperty("asset", s.str(0));
            p->setProperty("revision", (juce::int64)s.integer(1));
            p->setProperty("size", (juce::int64)s.integer(2));
            p->setProperty("relative", s.str(3));
            p->setProperty("overrides", juce::JSON::parse(s.str(4)));
            overrideRows.add(r);
        }
    }
    juce::Array<var> smartRows;
    try
    {
        Statement s(db, "SELECT id,name,query,root FROM smart_collections ORDER BY position,name");
        while (s.step())
        {
            auto r = var(new juce::DynamicObject);
            for (int i = 0; i < 4; ++i)
                r.getDynamicObject()->setProperty(std::array<const char *, 4>{"id", "name", "query", "root"}[(size_t)i],
                                                  s.str(i));
            smartRows.add(r);
        }
    }
    catch (const std::exception &)
    {
    }
    o->setProperty("smart", smartRows); // M13; optional on import (older backups have none).
    o->setProperty("collections", collectionRows);
    o->setProperty("references", referenceRows);
    o->setProperty("members", memberRows);
    o->setProperty("overrides", overrideRows);
    return doc;
}
String Catalog::importOrganization(const var &doc)
{
    metaRequire(doc["format"].toString() == "soundplus-organization" && (int)doc["version"] == 1 &&
                    doc["collections"].isArray() && doc["references"].isArray() && doc["members"].isArray() &&
                    doc["overrides"].isArray(),
                "Unsupported organization backup");
    auto identical = [&](const String &id, int64_t revision, int64_t size)
    {
        auto a = asset(id);
        return !a.id.isEmpty() && a.revision == revision && a.size == size;
    };
    int collectionsAdded = 0, referencesAdded = 0, membersAdded = 0, overridesApplied = 0, unresolved = 0,
        conflicts = 0;
    begin();
    try
    {
        for (auto &c : *doc["collections"].getArray())
        {
            auto name = c["name"].toString().trim();
            metaRequire(c["id"].toString().isNotEmpty() && name.isNotEmpty() && name.length() <= 200,
                        "Invalid collection in backup");
            Statement s(db, "INSERT OR IGNORE INTO collections(id,parent,name,folded,position) VALUES(?,?,?,?,?)");
            s.bind(1, c["id"].toString());
            s.bind(2, c["parent"].toString());
            s.bind(3, name);
            s.bind(4, name.toLowerCase());
            s.bind(5, (int64_t)c["position"]);
            s.step();
            if (sqlite3_changes(db) > 0)
                ++collectionsAdded;
            else if (Statement existing(db, "SELECT 1 FROM collections WHERE id=?"); true)
            {
                existing.bind(1, c["id"].toString());
                if (!existing.step())
                    ++conflicts; // Same name under the same parent already exists with another id.
            }
        }
        std::set<String> available;
        for (auto &r : *doc["references"].getArray())
        {
            if (!identical(r["asset"].toString(), (int64_t)r["revision"], (int64_t)r["size"]))
            {
                ++unresolved;
                continue;
            }
            Statement s(db, "INSERT OR IGNORE INTO library_refs(id,asset,root,name,first,last,revision,samples,rate,"
                            "snapshot,catalog,favorite,recent) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)");
            s.bind(1, r["id"].toString());
            s.bind(2, r["asset"].toString());
            s.bind(3, r["root"].toString());
            s.bind(4, r["name"].toString());
            s.bind(5, (int64_t)r["first"]);
            s.bind(6, (int64_t)r["last"]);
            s.bind(7, (int64_t)r["revision"]);
            s.bind(8, (int64_t)r["samples"]);
            sqlite3_bind_double(s.s, 9, (double)r["rate"]);
            s.bind(10, r["snapshot"].toString());
            s.bind(11, r["catalog"].toString());
            s.bind(12, (int64_t)((bool)r["favorite"] ? 1 : 0));
            s.bind(13, (int64_t)r["recent"]);
            s.step();
            if (sqlite3_changes(db) > 0)
                ++referencesAdded;
            else if ((bool)r["favorite"])
            {
                Statement f(db, "UPDATE library_refs SET favorite=1 WHERE id=?");
                f.bind(1, r["id"].toString());
                f.step();
            }
            available.insert(r["id"].toString());
        }
        for (auto &m : *doc["members"].getArray())
        {
            if (!available.count(m["reference"].toString()))
                continue;
            Statement s(db, "INSERT OR IGNORE INTO collection_members(collection,reference) "
                            "SELECT ?,? WHERE EXISTS(SELECT 1 FROM collections WHERE id=?)");
            s.bind(1, m["collection"].toString());
            s.bind(2, m["reference"].toString());
            s.bind(3, m["collection"].toString());
            s.step();
            membersAdded += sqlite3_changes(db) > 0;
        }
        if (auto *smart = doc["smart"].getArray())
            for (auto &c : *smart)
            {
                metaRequire(c["id"].toString().isNotEmpty() && c["name"].toString().trim().isNotEmpty() &&
                                c["query"].toString().trim().isNotEmpty(),
                            "Invalid smart collection in backup");
                Statement s(db, "INSERT OR IGNORE INTO smart_collections(id,name,query,root,position) VALUES(?,?,?,?,"
                                "COALESCE((SELECT max(position)+1 FROM smart_collections),0))");
                s.bind(1, c["id"].toString());
                s.bind(2, c["name"].toString().substring(0, 120));
                s.bind(3, c["query"].toString().substring(0, 1000));
                s.bind(4, c["root"].toString());
                s.step();
                collectionsAdded += sqlite3_changes(db) > 0;
            }
        juce::Array<var> rows;
        if (metadataSchema)
            for (auto &r : *doc["overrides"].getArray())
            {
                if (!identical(r["asset"].toString(), (int64_t)r["revision"], (int64_t)r["size"]) ||
                    !r["overrides"].isObject())
                {
                    ++unresolved;
                    continue;
                }
                auto a = asset(r["asset"].toString());
                ensureMeta(db, a.id);
                auto before = describeMetadata(a.id)["overrides"], after = before.clone();
                if (!after.isObject())
                    after = var(new juce::DynamicObject);
                for (auto &p : r["overrides"].getDynamicObject()->getProperties())
                {
                    auto key = p.name.toString();
                    metaRequire(editableMetadataKeys().contains(key) && p.value.isString() &&
                                    p.value.toString().length() <= 4096,
                                "Unknown or invalid catalog field in backup");
                    setMeta(after, key, p.value);
                }
                if (metaJson(before) != metaJson(after))
                {
                    rows.add(changeRow(a, before, after));
                    storeOverrides(db, a.id, after);
                    indexMetadata(a);
                    ++overridesApplied;
                }
            }
        saveChanges(db, rows);
        commit();
    }
    catch (...)
    {
        rollback();
        throw;
    }
    String report = "Restored " + String(collectionsAdded) + " collections, " + String(referencesAdded) +
                    " references, " + String(membersAdded) + " memberships and " + String(overridesApplied) +
                    " tag edits";
    if (unresolved > 0)
        report += juce::String::fromUTF8(" · ") + String(unresolved) +
                  " items skipped: their recordings are missing or changed (not relinked)";
    if (conflicts > 0)
        report += juce::String::fromUTF8(" · ") + String(conflicts) + " collections already exist under another name";
    return report;
}

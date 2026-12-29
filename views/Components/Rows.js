.pragma library

// The rows of a list a backend sent, read the same way whether they came as
// an array or as a RowList (src/util/RowList.h), whose rows become JavaScript
// objects only as they are read: a view of thousands of them reads the rows
// it shows, and what it looks for in every row a key at a time.

// Whether these are a RowList, told by a method of its own. Not by
// Array.isArray(): of a QVariantList that says yes with Qt 6.8 and no with
// 6.12, where the list stays C++'s and is read as an array all the same.
function isRowList(rows) {
    return typeof rows.column === "function"
}

// The row at an index, or undefined.
function at(rows, index) {
    if (!rows)
        return undefined
    return isRowList(rows) ? rows.at(index) : rows[index]
}

// A key's value in every row, in order.
function column(rows, key) {
    if (!rows)
        return []
    return isRowList(rows) ? rows.column(key)
                           : rows.map(function(row) { return row ? row[key] : undefined })
}

// The first row with a value for a key (other than false, 0 and ""), and the
// first whose value it is; -1 where there is none.
function first(rows, key) {
    if (!rows)
        return -1
    if (isRowList(rows))
        return rows.first(key)
    for (var i = 0; i < rows.length; ++i)
        if (rows[i] && rows[i][key])
            return i
    return -1
}
function indexOf(rows, key, value) {
    if (!rows)
        return -1
    return isRowList(rows) ? rows.indexOf(key, value) : column(rows, key).indexOf(value)
}

// The rows with others (an array) ahead of them.
function after(head, rows) {
    if (!rows)
        return head
    if (!isRowList(rows))
        return head.concat(rows)
    return head.length > 0 ? rows.after(head) : rows
}

// Every row in an array: for a short list, or one gone through whole.
function all(rows) {
    if (!rows)
        return []
    return isRowList(rows) ? rows.all() : rows
}

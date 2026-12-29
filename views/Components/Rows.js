.pragma library

// The rows of a list a backend sent, read the same way whether they came as
// an array or as a RowList (src/util/RowList.h), whose rows become JavaScript
// objects only as they are read: a view of thousands of them reads the rows
// it shows, and what it looks for in every row a key at a time.

// The row at an index, or undefined.
function at(rows, index) {
    if (!rows)
        return undefined
    return Array.isArray(rows) ? rows[index] : rows.at(index)
}

// A key's value in every row, in order.
function column(rows, key) {
    if (!rows)
        return []
    return Array.isArray(rows) ? rows.map(function(row) { return row ? row[key] : undefined })
                               : rows.column(key)
}

// The rows with others (an array) ahead of them.
function after(head, rows) {
    if (Array.isArray(rows))
        return head.concat(rows)
    return head.length > 0 ? rows.after(head) : rows
}

// Every row in an array: for a short list, or one gone through whole.
function all(rows) {
    if (!rows)
        return []
    return Array.isArray(rows) ? rows : rows.all()
}

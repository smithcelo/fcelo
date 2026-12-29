#pragma once
#include <algorithm>
#include <vector>

// Grupos de uma peça (barra, laje, sapata, escada, poço): "group" é o primeiro, 0 se não houver
// nenhum, e "moreGroups" os outros, em ordem. Servem só para mostrar, ocultar e selecionar.
namespace viga::model {
template <class T> bool belongs(const T& piece, int group) {
    return group && (piece.group == group || std::binary_search(piece.moreGroups.begin(), piece.moreGroups.end(), group));
}
template <class T> void join(T& piece, int group) {
    if (!group || belongs(piece, group)) return;
    if (!piece.group) piece.group = group;
    else piece.moreGroups.insert(std::lower_bound(piece.moreGroups.begin(), piece.moreGroups.end(), group), group);
}
template <class T> void leave(T& piece, int group) {
    if (!group) return;
    std::erase(piece.moreGroups, group);
    if (piece.group != group) return;
    piece.group = piece.moreGroups.empty() ? 0 : piece.moreGroups.front();
    if (piece.group) piece.moreGroups.erase(piece.moreGroups.begin());
}
template <class T> std::vector<int> groupsOf(const T& piece) {
    std::vector<int> out = piece.moreGroups;
    if (piece.group) out.insert(out.begin(), piece.group);
    return out;
}
// Os de outra peça, sem mexer no resto.
template <class T> void copyGroups(T& piece, const T& from) { piece.group = from.group, piece.moreGroups = from.moreGroups; }
template <class T> void clearGroups(T& piece) { piece.group = 0, piece.moreGroups.clear(); }
}

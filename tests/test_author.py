#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Host mirror of author normalization + display modes (TZ §4.2)."""
from __future__ import annotations

import re
import sys

GIVEN = {
    "александр", "алексей", "анатолий", "андрей", "антон", "артём", "артем",
    "борис", "вадим", "валентин", "валерий", "василий", "виктор", "виталий",
    "владимир", "владислав", "вячеслав", "геннадий", "георгий", "григорий",
    "даниил", "денис", "дмитрий", "евгений", "егор", "иван", "игорь", "илья",
    "кирилл", "константин", "лев", "леонид", "максим", "михаил", "николай",
    "олег", "павел", "пётр", "петр", "роман", "сергей", "станислав", "степан",
    "тимофей", "фёдор", "федор", "юрий", "ярослав",
    "александра", "алина", "анастасия", "анна", "валентина", "вера", "виктория",
    "галина", "дарья", "екатерина", "елена", "ирина", "лариса", "людмила",
    "мария", "марина", "наталья", "нина", "ольга", "светлана", "софья", "софия",
    "тамара", "татьяна", "юлия",
}

PAT_RE = re.compile(r"(ович|евич|овна|евна|ична|инична)$", re.IGNORECASE)


def norm(s: str) -> str:
    return s.strip().lower().replace("ё", "е")


def parse(author: str) -> dict:
    tokens = [t.strip(".").strip() for t in re.split(r"[\s,;/|]+", author.strip()) if t.strip()]
    if not tokens:
        raise ValueError("empty")
    surname = given = patronymic = ""
    if len(tokens) == 1:
        surname, given = tokens[0], "Unknown"
    elif len(tokens) == 2:
        a, b = tokens
        if norm(a) in GIVEN and norm(b) not in GIVEN:
            given, surname = a, b
        elif norm(b) in GIVEN and norm(a) not in GIVEN:
            surname, given = a, b
        else:
            surname, given = a, b
    else:
        if PAT_RE.search(tokens[2]):
            if norm(tokens[0]) in GIVEN:
                given, surname, patronymic = tokens[0], tokens[1], tokens[2]
            else:
                surname, given, patronymic = tokens[0], tokens[1], tokens[2]
        elif norm(tokens[0]) in GIVEN:
            given, surname = tokens[0], tokens[1]
            patronymic = tokens[2] if len(tokens) > 2 else ""
        else:
            surname, given = tokens[0], tokens[1]
            patronymic = tokens[2] if len(tokens) > 2 else ""
    return {
        "surname": surname,
        "given": given,
        "patronymic": patronymic,
        "match_key": f"{norm(surname)}|{norm(given)}",
    }


def format_disp(a: dict, mode: str) -> str:
    if mode == "surname_given":
        return f"{a['surname']} {a['given']}"
    if mode == "surname_given_patronymic":
        if a["patronymic"]:
            return f"{a['surname']} {a['given']} {a['patronymic']}"
        return f"{a['surname']} {a['given']}"
    return f"{a['given']} {a['surname']}"


def same(a: dict, b: dict) -> bool:
    if a["match_key"] != b["match_key"]:
        return False
    if a["patronymic"] and b["patronymic"] and norm(a["patronymic"]) != norm(b["patronymic"]):
        return False
    return True


def from_parts(first: str, middle: str, last: str) -> dict:
    # mirror C structured path
    if " " not in first and " " not in last:
        if norm(first) in GIVEN and norm(last) not in GIVEN:
            given, surname = first, last
        elif norm(last) in GIVEN and norm(first) not in GIVEN:
            surname, given = first, last
        else:
            given, surname = first, last
        return {
            "surname": surname,
            "given": given,
            "patronymic": middle or "",
            "match_key": f"{norm(surname)}|{norm(given)}",
        }
    return parse(f"{last} {first} {middle}".strip())


def main() -> int:
    a = parse("Михаил Атаманов")
    b = parse("Атаманов Михаил")
    c = parse("Атаманов Михаил Петрович")
    assert a["match_key"] == "атаманов|михаил"
    assert same(a, b) and same(a, c)
    assert format_disp(a, "given_surname") == "Михаил Атаманов"
    assert format_disp(a, "surname_given") == "Атаманов Михаил"
    assert format_disp(c, "surname_given_patronymic") == "Атаманов Михаил Петрович"
    fb2 = from_parts("Михаил", "Петрович", "Атаманов")
    assert same(a, fb2)
    # swapped FB2 fields
    swapped = from_parts("Атаманов", "", "Михаил")
    assert same(a, swapped)
    print("test_author.py OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())

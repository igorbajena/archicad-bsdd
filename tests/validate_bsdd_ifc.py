"""Verify the IFC4 bSDD proof of concept without Archicad or its add-on."""

import argparse
from collections import Counter
from importlib.metadata import version
import json
from pathlib import Path

import ifcopenshell


def dictionary_fields(entity):
    return entity.Location, entity.Edition, entity.Name, entity.Source


def dictionary_identity(entity):
    return entity.Location, entity.Edition


def source_classification(reference):
    source = reference.ReferencedSource
    seen = {reference.id()}
    while source is not None and source.is_a("IfcClassificationReference"):
        if source.id() in seen:
            raise ValueError(f"Cyclic ReferencedSource at #{source.id()}")
        seen.add(source.id())
        source = source.ReferencedSource
    return source


def classification_signature(entity):
    if entity.is_a("IfcClassification"):
        return (
            "IfcClassification", dictionary_fields(entity), entity.EditionDate,
            entity.Description, entity.ReferenceTokens,
        )
    if not entity.is_a("IfcClassificationReference"):
        raise ValueError(f"Unexpected classification select at #{entity.id()}")
    source_classification(entity)
    source = entity.ReferencedSource
    return (
        "IfcClassificationReference", entity.Location, entity.Identification, entity.Name,
        entity.Description, entity.Sort, classification_signature(source) if source is not None else None,
    )


def is_test_dictionary(entity, expected_dictionary):
    return entity is not None and (
        entity.Location == expected_dictionary["location"] or entity.Name == expected_dictionary["name"]
    )


def inspect(model, expected_dictionary, expected_uris):
    def is_bsdd(reference):
        return reference.is_a("IfcClassificationReference") and (
            reference.Location in expected_uris
            or is_test_dictionary(source_classification(reference), expected_dictionary)
        )

    elements = model.by_type("IfcElement")
    identities = {
        element.GlobalId: (element.is_a(), element.Tag, element.Name, getattr(element, "PredefinedType", None))
        for element in elements
    }
    if len(identities) != len(elements) or None in identities:
        raise ValueError("An IfcElement has a duplicate or missing GlobalId")

    type_objects = model.by_type("IfcTypeObject")
    types = {
        obj.GlobalId: (obj.is_a(), obj.Name, getattr(obj, "PredefinedType", None)) for obj in type_objects
    }
    if len(types) != len(type_objects) or None in types:
        raise ValueError("An IfcTypeObject has a duplicate or missing GlobalId")
    type_links = Counter(
        (element.GlobalId, relation.RelatingType.GlobalId)
        for relation in model.by_type("IfcRelDefinesByType")
        for element in relation.RelatedObjects
    )

    native = Counter()
    bsdd_links = Counter()
    bsdd_relationship_ids = set()
    for relation in model.by_type("IfcRelAssociatesClassification"):
        classification = relation.RelatingClassification
        if is_bsdd(classification):
            bsdd_relationship_ids.add(relation.id())
            source = source_classification(classification)
            for element in relation.RelatedObjects:
                bsdd_links[
                    element.GlobalId,
                    element.is_a(),
                    classification.Location,
                    classification.Identification,
                    classification.Name,
                    classification.ReferencedSource is not None
                    and classification.ReferencedSource.is_a("IfcClassification"),
                    dictionary_fields(source) if source is not None else None,
                ] += 1
        else:
            signature = classification_signature(classification)
            for element in relation.RelatedObjects:
                native[element.GlobalId, element.is_a(), signature] += 1

    references = [entity for entity in model.by_type("IfcClassificationReference") if is_bsdd(entity)]
    dictionaries = [
        entity for entity in model.by_type("IfcClassification") if is_test_dictionary(entity, expected_dictionary)
    ]
    dictionary_definitions = Counter(dictionary_identity(entity) for entity in dictionaries)
    reference_definitions = Counter()
    for reference in references:
        source = source_classification(reference)
        reference_definitions[dictionary_identity(source) if source is not None else None, reference.Location] += 1

    return {
        "elements": identities, "types": types, "type_links": type_links, "native": native, "links": bsdd_links,
        "relationship_count": len(bsdd_relationship_ids), "reference_count": len(references),
        "dictionary_definitions": dictionary_definitions, "reference_definitions": reference_definitions,
    }


def validate(baseline, enriched, expected):
    lines = ["# Walidacja eksportu IFC4 bSDD", "", f"IfcOpenShell {version('ifcopenshell')}"]
    failures = []

    def require(condition, message):
        if not condition:
            failures.append(message)

    d = expected["dictionary"]
    dictionary = d["location"], d["edition"], d["name"], d["source"]
    concepts = expected["concepts"]
    uris = {concept["location"] for concept in concepts.values()}
    for model, label in ((baseline, "Bazowy"), (enriched, "Z hookiem")):
        lines.append(f"- {label} — schemat `{model.schema_identifier}`")
        require(model.schema == "IFC4" and not model.schema_identifier.startswith("IFC4X"),
                f"{label} ma schemat {model.schema_identifier}, wymagany IFC4.")
    if failures:
        lines += ["", "**Wynik: FAIL**", "", *[f"- {failure}" for failure in failures]]
        return "\n".join(lines) + "\n", False

    control = inspect(baseline, d, uris)
    result = inspect(enriched, d, uris)
    require(baseline.header.file_description.description == enriched.header.file_description.description,
            "Modele mają różne MVD lub opcje eksportu zapisane w nagłówku IFC.")
    require(not control["links"] and not control["reference_count"] and not control["dictionary_definitions"],
            "Eksport bazowy zawiera definicje lub powiązania badanego słownika bSDD.")
    require(control["elements"] == result["elements"],
            "Zmieniły się identyfikatory, typy IFC, PredefinedType, nazwy lub Tag elementów.")
    require(control["types"] == result["types"] and control["type_links"] == result["type_links"],
            "Zmieniły się obiekty typu IFC lub przypisania elementów do typów.")
    require(control["native"] == result["native"], "Zmieniły się klasyfikacje spoza badanego słownika bSDD.")

    assigned = Counter()
    wall_ids = set()
    lines += ["", "## Ściany", ""]
    for label, wall in expected["walls"].items():
        guid = wall["global_id"]
        require(guid not in wall_ids, f"Manifest powtarza GlobalId {guid}.")
        wall_ids.add(guid)
        ifc_type, tag, name, _ = result["elements"].get(guid, (None, None, None, None))
        require(ifc_type == "IfcWall", f"Ściana {label} nie jest IfcWall.")
        expected_tag = wall.get("tag")
        if expected_tag is not None:
            require(tag == expected_tag, f"Ściana {label} ma inny Tag.")
        if "name" in wall:
            require(name == wall["name"], f"Ściana {label} ma inną nazwę IFC.")
        lines.append(f"- **{label}** · {name} · `{guid}`")
        rows = [(row, count) for row, count in result["links"].items() if row[0] == guid]
        if not rows:
            lines.append("  - Brak przypisań bSDD.")
        for (_, _, uri, code, concept_name, direct, source), count in rows:
            lines.append(f"  - {concept_name} · `{code}` · `{uri}` · liczba powiązań **{count}**")
            if source is not None:
                location, edition, dictionary_name, organization = source
                target = "bezpośredni" if direct else "pośredni"
                lines.append(
                    f"    - `ReferencedSource` {target} · {dictionary_name} · wydanie {edition} · "
                    f"organizacja `{organization}` · `{location}`"
                )
            else:
                lines.append("    - Brak `ReferencedSource`.")
        native_rows = [entry for entry in result["native"] if entry[0] == guid]
        lines.append(f"  - Powiązania klasyfikacji spoza badanego słownika: {sum(result['native'][row] for row in native_rows)}.")
        for key in wall["concepts"]:
            concept = concepts[key]
            assigned[guid, "IfcWall", concept["location"], concept["identification"], concept["name"], True, dictionary] += 1

    require(assigned == result["links"],
            "Graf przypisań różni się od oczekiwanego. Sprawdź obiekty, pola referencji i ReferencedSource.")
    links_by_identity = Counter()
    for (guid, _, uri, _, _, _, source), count in result["links"].items():
        dictionary_key = source[:2] if source is not None else None
        links_by_identity[guid, dictionary_key, uri] += count
    duplicate_assignments = sum(count - 1 for count in links_by_identity.values())
    duplicate_dictionaries = sum(count - 1 for count in result["dictionary_definitions"].values())
    duplicate_references = sum(count - 1 for count in result["reference_definitions"].values())
    require(not duplicate_assignments, "Wykryto powtórzone powiązania element–pojęcie.")
    require(not duplicate_dictionaries and not duplicate_references, "Wykryto powtórzone definicje bSDD.")
    require(set(result["dictionary_definitions"]) == {(d["location"], d["edition"])},
            "Nieoczekiwany słownik bSDD.")
    require(set(result["reference_definitions"]) == {((d["location"], d["edition"]), uri) for uri in uris},
            "Nieoczekiwany zestaw definicji pojęć bSDD.")

    lines += [
        "", "## Liczby i porównanie", "",
        f"- Unikatowe słowniki bSDD — {len(result['dictionary_definitions'])}",
        f"- Unikatowe pojęcia bSDD — {len(result['reference_definitions'])}",
        f"- Encje IfcClassificationReference dla bSDD — {result['reference_count']}",
        f"- Encje IfcRelAssociatesClassification dla bSDD — {result['relationship_count']}",
        f"- Rzeczywiste powiązania bSDD element–pojęcie — {sum(result['links'].values())}",
        f"- Duplikaty definicji słowników / pojęć — {duplicate_dictionaries} / {duplicate_references}",
        f"- Duplikaty powiązań — {duplicate_assignments}",
        f"- Porównane elementy z GlobalId, typem IFC, PredefinedType, nazwą i Tag — "
        f"{len(control['elements'])} / {len(result['elements'])}",
        f"- Obiekty typu IFC i ich powiązania z elementami — "
        f"{len(result['types'])} / {sum(result['type_links'].values())}",
        f"- Powiązania klasyfikacji spoza badanego słownika, bazowy / z hookiem — "
        f"{sum(control['native'].values())} / {sum(result['native'].values())}",
        "", f"**Wynik: {'FAIL' if failures else 'PASS'}**",
    ]
    if failures:
        lines += ["", *[f"- {failure}" for failure in failures]]
        for label, difference in (("Brakujące", assigned - result["links"]), ("Nadmiarowe", result["links"] - assigned)):
            if difference:
                lines += ["", f"### {label} powiązania", "", *[f"- `{row}` × {count}" for row, count in difference.items()]]
    return "\n".join(lines) + "\n", not failures


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("enriched", type=Path)
    parser.add_argument("expected", type=Path)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    expected = json.loads(args.expected.read_text(encoding="utf-8-sig"))
    report, success = validate(ifcopenshell.open(args.baseline), ifcopenshell.open(args.enriched), expected)
    if args.report:
        args.report.write_text(report, encoding="utf-8")
    print(report, end="")
    return 0 if success else 1


if __name__ == "__main__":
    raise SystemExit(main())

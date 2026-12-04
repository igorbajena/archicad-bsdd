# Natywny eksport klasyfikacji bSDD do IFC4

Hook eksportuje zapisane przypisania kategorii `Class` do instancji elementów. Materiały, zestawy właściwości oraz pozostałe kategorie mają odrębne mapowanie i wymagają osobnej obsługi.

| Dane w PLN | Pole IFC4 |
|---|---|
| Nazwa słownika | `IfcClassification.Name` |
| Kod organizacji | `IfcClassification.Source` |
| Wydanie słownika | `IfcClassification.Edition` |
| Oryginalny URI słownika | `IfcClassification.Location` |
| Nazwa klasy | `IfcClassificationReference.Name` |
| Kod klasy | `IfcClassificationReference.Identification` |
| Oryginalny URI klasy | `IfcClassificationReference.Location` |

Jeśli API bSDD nie dostarczyło kodu klasy, dodatek używa zapisanego `ReferenceCode` jako własnej reguły zastępczej. Jeżeli oba pola są puste, `Identification` pozostaje puste. [Mapowanie buildingSMART](https://github.com/buildingSMART/bSDD/blob/master/Documentation/bSDD-IFC%20documentation.md)

## Eksport porównawczy

Przy otwartym PLN użyj `bSDD IFC > Export bSDD classifications to IFC`. Zaznaczenie w menu oznacza, że hook jest zarejestrowany. Do eksportu bazowego odznacz pozycję. Do drugiego eksportu zaznacz ją ponownie. W obu przypadkach użyj tego samego translatora IFC4 i tego samego zakresu modelu. Po ponownym uruchomieniu dodatku następuje próba rejestracji hooka.

Jeśli zapisany układ menu Archicada pomija nowe polecenie, otwórz `Options > Work Environment > Work Environment > Menus`. Wybierz `All new commands in alphabetical order` i dodaj `Export bSDD classifications to IFC` do wybranego menu. W instancji testowej polecenie dodano do istniejącego menu `bSDD Palette`.

## Niezależny odczyt

Walidator uruchomiono z IfcOpenShell `0.9.0.post1` w osobnym środowisku Pythona. Każda pozycja w `RelatedObjects` jest jednym powiązaniem element–pojęcie. Kilka elementów może wskazywać tę samą referencję.

```powershell
python -m venv .venv-ifc
.\.venv-ifc\Scripts\python.exe -m pip install ifcopenshell==0.9.0.post1
.\.venv-ifc\Scripts\python.exe validate_bsdd_ifc.py baseline.ifc with-bsdd.ifc expected.json --report validation.md
```

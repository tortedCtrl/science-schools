## ADDED Requirements

### Requirement: Optional free snapshot source
Система MUST поддерживать `api`, `database` и `snapshot` через обязательный `ingestion.source`. Snapshot MUST читать бесплатный публичный OpenAlex Snapshot без API-ключа и вызовов API сущностей. Путь API-загрузки российских авторов и его RU-фильтр MUST сохраняться.

#### Scenario: API source
- **WHEN** настроен `ingestion.source=api`
- **THEN** запускается прежняя API-загрузка российских авторов независимо от настроек snapshot

#### Scenario: Free snapshot
- **WHEN** выбран `snapshot` и API-ключа нет
- **THEN** manifest и файлы читаются из публичного хранилища без OpenAlex API-вызовов

### Requirement: Configurable percentage of works files
Система MUST принимать конечный `snapshot.download_percent` в диапазоне `0 < p <= 100` и выбирать `ceil(F*p/100)` файлов `works` из manifest независимо от порядка записей в нём. Состав частичной выборки MAY меняться между запусками и окружениями. Не выбранные файлы MUST NOT скачиваться. При 100% MUST выбираться все файлы. Отдельных лимитов GB, числа файлов или процента публикаций для алгоритмов в MVP нет.

#### Scenario: Partial download
- **WHEN** manifest содержит 100 файлов и p=10
- **THEN** загружаются 10 файлов, а фактическая доля байтов/работ сообщается отдельно

#### Scenario: Full download
- **WHEN** p=100
- **THEN** загружаются все файлы `works` из manifest

#### Scenario: Invalid percentage
- **WHEN** p равно 0, больше 100 или не является конечным числом
- **THEN** конфигурация отклоняется до скачивания

### Requirement: Record-by-record JSONL reading
Система MUST параллельно скачивать выбранные JSONL.gz файлы целиком, распаковывать их в RAM и разбирать JSONL построчно. После ограниченных повторов файл с ошибкой сети, gzip или формата MUST быть пропущен целиком и записан в лог; остальные файлы продолжают обрабатываться.

#### Scenario: Corrupt selected file
- **WHEN** один из выбранных файлов повреждён после повторов
- **THEN** его записи не попадают в граф, остальные файлы обрабатываются, а итог помечается `partial`

#### Scenario: No successful files
- **WHEN** не удалось обработать ни один выбранный файл
- **THEN** запуск завершается ошибкой без публикации пустого графа

#### Scenario: Interrupted MVP import
- **WHEN** загрузка прерывается до сохранения данных
- **THEN** следующий запуск начинает загрузку заново; HTTP этого процесса начинает слушать порт только после завершения импорта

# Выгрузка OpenAlex через BigQuery Sandbox

## Что требуется для запуска

1. Создать или выбрать Google Cloud проект и включить для него BigQuery
   Sandbox. Для Sandbox не требуется добавлять платёжную карту или связывать
   проект с billing account.
2. Установить [Google Cloud CLI](https://cloud.google.com/sdk/docs/install).
   Он нужен для Application Default Credentials.
3. Установить зависимости утилиты и пройти аутентификацию:

   ```sh
   python3 -m venv .venv-bigquery
   source .venv-bigquery/bin/activate
   python -m pip install -r tools/openalex_bigquery/requirements.txt
   gcloud auth application-default login
   ```

4. Подготовить локальную директорию с достаточным свободным местом для
   выгрузки.

ID Google Cloud проекта передаётся экспортёру через `--project` в командах
ниже. В `backend/config.json` его указывать не нужно; авторизация выполняется
через Application Default Credentials.

## 1. Проверить объём сканирования

Замените `YOUR_SANDBOX_PROJECT` на ID проекта. Команда выполняет dry run и
показывает оценку объёма чтения:

```sh
python tools/openalex_bigquery/export_openalex_russian.py estimate \
  --project YOUR_SANDBOX_PROJECT
```

Перед экспортом убедитесь, что оценка укладывается в оставшуюся месячную
квоту проекта. По умолчанию используется таблица
`bigquery-public-data.openalex.works`; при необходимости укажите другую через
`--source-table`.

## 2. Выполнить или возобновить выгрузку

Замените значения проекта, пути и ID выгрузки на свои. При возобновлении
используйте те же `--output-dir` и `--release-id`:

```sh
python tools/openalex_bigquery/export_openalex_russian.py export \
  --project YOUR_SANDBOX_PROJECT \
  --output-dir /path/to/openalex-export \
  --release-id YOUR_RELEASE_ID
```

Работы с аффилиациями российских учреждений сохраняются в gzip JSONL-файлы:

```text
/path/to/openalex-export/YOUR_RELEASE_ID/
  part_00000.gz
  part_00001.gz
  ...
```

Выгрузка использует временный результат BigQuery, доступный до 24 часов.
Контрольная точка `.export-state.json` позволяет продолжить скачивание в этот
период. Если результат истёк, для нового полного сканирования задайте новый
`--release-id`.

## 3. Запустить приложение с выгрузкой

В корневом `.env` задайте путь к каталогу, внутри которого находится
директория с `part_*.gz`:

```dotenv
OPENALEX_SNAPSHOT_DIR=/path/to/openalex-export
```

`docker-compose.yml` монтирует этот путь в backend-контейнер как
`/var/lib/science-schools/snapshot` только для чтения. В `backend/config.json`
укажите корректный ключ `snapshot` и ID каталога выгрузки:

```json
{
  "ingestion": { "source": "snapshot" },
  "snapshot": {
    "mode": "archive",
    "archive_dir": "/var/lib/science-schools/snapshot",
    "release_date": "YOUR_RELEASE_ID",
    "download_percent": 100,
    "filter_russian_authors": false
  },
  "pipeline": {
    "algorithms": ["graphchi"],
    "parallelism": 4,
    "graphchi_memory_mb": 256
  }
}
```

При `filter_russian_authors: false` backend пропускает сбор российских
авторских ID и повторную фильтрацию работ, затем запускает алгоритмы,
заданные в `pipeline.algorithms`. После настройки пересоберите и запустите
backend:

```sh
docker compose build backend
docker compose up -d backend
```

## Проверить утилиту

```sh
python -m unittest discover -s tools/openalex_bigquery
```

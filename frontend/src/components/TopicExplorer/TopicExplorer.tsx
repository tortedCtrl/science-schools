import { useEffect, useMemo, useState } from 'react';
import {
  fetchClustersByTopic,
  fetchAuthorsByTopic,
  fetchTopics,
  type TopicCluster,
  type TopicAuthorsPage,
  type TopicInfo,
} from '../../hooks/backend';
import type { AlgorithmMode } from '../../types';
import './TopicExplorer.css';

type ResultKind = 'clusters' | 'authors';

type Props = {
  algorithm: AlgorithmMode;
  onAuthorChoose: (authorId: number) => void;
};

// Год храним строкой, пока пользователь печатает; нормализуем на blur.
const parseYear = (raw: string): number | '' => {
  const trimmed = raw.trim();
  if (trimmed === '') return '';
  const n = Number(trimmed);
  if (!Number.isFinite(n)) return '';
  return Math.trunc(n);
};

const clampYear = (n: number): number =>
  Math.min(2100, Math.max(1900, n));

export function TopicExplorer({ algorithm, onAuthorChoose }: Props) {
  const [topics, setTopics] = useState<TopicInfo[]>([]);
  const [topicsLoading, setTopicsLoading] = useState(true);
  const [topicsError, setTopicsError] = useState<string | null>(null);
  const [topicQuery, setTopicQuery] = useState('');
  const [topicId, setTopicId] = useState<string | null>(null);

  const [clusterResult, setClusterResult] = useState<{
    key: string;
    data: TopicCluster[];
  } | null>(null);
  const [clusterFailure, setClusterFailure] = useState<{
    key: string;
    message: string;
  } | null>(null);
  const [resultKind, setResultKind] = useState<ResultKind>('authors');
  const [minMembers, setMinMembers] = useState(1);
  const [authorQuery, setAuthorQuery] = useState('');
  const [organizationQuery, setOrganizationQuery] = useState('');
  const [minArticles, setMinArticles] = useState(1);
  const [authorPage, setAuthorPage] = useState(0);
  const [appliedName, setAppliedName] = useState('');
  const [appliedOrganization, setAppliedOrganization] = useState('');
  const [authorResult, setAuthorResult] = useState<{
    key: string;
    data: TopicAuthorsPage;
  } | null>(null);
  const [authorFailure, setAuthorFailure] = useState<{
    key: string;
    message: string;
  } | null>(null);
  const [sortBy, setSortBy] = useState<'size' | 'id' | 'weight'>('size');
  const [minTopicWeight, setMinTopicWeight] = useState(0);
  // FIX: годы — строки, чтобы промежуточный ввод не залипал на 1900/2100.
  const [yearFrom, setYearFrom] = useState<string>('');
  const [yearTo, setYearTo] = useState<string>('');
  const [minTopicScore, setMinTopicScore] = useState(0);
  const [minCollaborators, setMinCollaborators] = useState(0);
  const [authorSort, setAuthorSort] = useState<'articles' | 'recent' | 'name'>('articles');
  const [expandedIds, setExpandedIds] = useState<Set<number>>(() => new Set());

  useEffect(() => {
    let active = true;
    fetchTopics()
      .then((data) => {
        if (active) setTopics(data);
      })
      .catch((error: unknown) => {
        console.error('Topics API error:', error);
        if (active) setTopicsError('Не удалось получить темы с сервера');
      })
      .finally(() => {
        if (active) setTopicsLoading(false);
      });
    return () => { active = false; };
  }, []);

  // Тема не обязательна для авторов (topic_id = ''), но нужна для кластеров.
  const clustersNeedTopic = resultKind === 'clusters';
  const queryKey = topicId && clustersNeedTopic
    ? JSON.stringify([algorithm, topicId, minMembers, minTopicWeight, sortBy])
    : null;

  const clusters = useMemo(
    () => queryKey === clusterResult?.key ? clusterResult.data : [],
    [queryKey, clusterResult]
  );
  const clustersError = queryKey === clusterFailure?.key
    ? clusterFailure.message : null;
  const clustersLoading = !!queryKey &&
    clusterResult?.key !== queryKey && clusterFailure?.key !== queryKey;

  useEffect(() => {
    if (!queryKey || !topicId || !clustersNeedTopic) return;
    let active = true;
    const requestKey = queryKey;
    fetchClustersByTopic(algorithm, topicId, {
      minMembers,
      minTopicWeight,
      sort: sortBy,
    })
      .then((data) => {
        if (!active) return;
        setClusterFailure(null);
        setClusterResult({ key: requestKey, data });
      })
      .catch((error: unknown) => {
        console.error('Topic clusters API error:', error);
        if (!active) return;
        setClusterResult(null);
        setClusterFailure({
          key: requestKey,
          message: 'Не удалось найти кластеры по теме',
        });
      });
    return () => { active = false; };
  }, [algorithm, topicId, queryKey, clustersNeedTopic, minMembers,
    minTopicWeight, sortBy]);

  const availableTopics = useMemo(() => {
    const q = topicQuery.trim().toLocaleLowerCase();
    return topics
      .filter((topic) =>
        !q || topic.topic_name.toLocaleLowerCase().includes(q) ||
        topic.topic_id.toLocaleLowerCase().includes(q)
      )
      .sort((a, b) => b.article_count - a.article_count ||
        a.topic_name.localeCompare(b.topic_name, 'ru'));
  }, [topics, topicQuery]);

  const selectedTopic = topics.find((topic) => topic.topic_id === topicId);

  // Debounce text inputs so every keystroke does not trigger a SQL request.
  useEffect(() => {
    const handle = window.setTimeout(() => {
      setAppliedName(authorQuery.trim());
      setAppliedOrganization(organizationQuery.trim());
    }, 350);
    return () => window.clearTimeout(handle);
  }, [authorQuery, organizationQuery]);

  // FIX: парсим годы из строк; пустое => '' (в запрос уйдёт 0).
  const parsedYearFrom = parseYear(yearFrom);
  const parsedYearTo = parseYear(yearTo);
  const invalidYears =
    parsedYearFrom !== '' && parsedYearTo !== '' && parsedYearFrom > parsedYearTo;
  const authorTopicId = topicId ?? '';
  const authorOptions = [authorTopicId, appliedName, appliedOrganization, minArticles,
    authorPage, parsedYearFrom, parsedYearTo, minTopicScore, minCollaborators, authorSort];
  const authorsKey = resultKind === 'authors' && !invalidYears
    ? JSON.stringify(authorOptions)
    : null;
  const authorsLoading = Boolean(authorsKey &&
    authorResult?.key !== authorsKey && authorFailure?.key !== authorsKey);
  const authorsError = authorsKey === authorFailure?.key
    ? authorFailure.message : null;
  const authorsPage = authorsKey === authorResult?.key
    ? authorResult.data : null;

  useEffect(() => {
    if (resultKind !== 'authors' || invalidYears) return;
    let active = true;
    const requestKey = JSON.stringify([
      authorTopicId, appliedName, appliedOrganization, minArticles, authorPage,
      parsedYearFrom, parsedYearTo, minTopicScore, minCollaborators, authorSort,
    ]);
    fetchAuthorsByTopic(authorTopicId, {
      name: appliedName,
      organization: appliedOrganization,
      minArticles,
      yearFrom: parsedYearFrom === '' ? 0 : parsedYearFrom,
      yearTo: parsedYearTo === '' ? 0 : parsedYearTo,
      // FIX: без темы релевантность не имеет смысла — шлём 0.
      minScore: topicId ? minTopicScore : 0,
      minCollaborators,
      sort: authorSort,
      limit: 50,
      offset: authorPage * 50,
    }).then((data) => {
      if (active) setAuthorResult({ key: requestKey, data });
    }).catch((error: unknown) => {
      console.error('Authors by topic API error:', error);
      if (active) setAuthorFailure({
        key: requestKey,
        message: 'Не удалось получить авторов',
      });
    });
    return () => { active = false; };
  }, [authorTopicId, resultKind, appliedName, appliedOrganization, minArticles,
    authorPage, parsedYearFrom, parsedYearTo, minTopicScore, minCollaborators,
    authorSort, invalidYears, topicId]);

  const chooseTopic = (topic: TopicInfo) => {
    setTopicId(topic.topic_id);
    setTopicQuery(topic.topic_name);
    setAuthorQuery('');
    setOrganizationQuery('');
    setMinArticles(1);
    setYearFrom('');
    setYearTo('');
    setMinTopicScore(0);
    setMinCollaborators(0);
    setAuthorSort('articles');
    setMinTopicWeight(0);
    setMinMembers(1);
    setAuthorPage(0);
    setAppliedName('');
    setAppliedOrganization('');
    setExpandedIds(new Set());
  };

  const clearTopic = () => {
    setTopicId(null);
    setTopicQuery('');
    setExpandedIds(new Set());
    if (resultKind !== 'authors') setResultKind('authors');
  };

  const toggleCluster = (id: number) => {
    setExpandedIds((current) => {
      const next = new Set(current);
      if (next.has(id)) next.delete(id);
      else next.add(id);
      return next;
    });
  };

  // FIX: релевантность темы имеет смысл только при выбранной теме.
  const scoreDisabled = !topicId;

  return (
    <section className="topic-explorer" aria-label="Поиск по научным темам">
      <h3>Поиск по темам</h3>

      <label className="topic-explorer-label" htmlFor="topic-search-input">
        Доступные темы {topicsLoading ? '(загрузка...)' : `(${topics.length})`}
      </label>
      <div className="topic-explorer-search">
        <input
          id="topic-search-input"
          type="search"
          value={topicQuery}
          placeholder="Начните вводить тему..."
          disabled={topicsLoading}
          onChange={(event) => {
            setTopicQuery(event.target.value);
            setTopicId(null);
          }}
        />
        {(topicId || topicQuery) && (
          <button type="button" className="topic-explorer-clear"
            onClick={clearTopic} aria-label="Очистить выбор темы">×</button>
        )}
      </div>
      {topicsError && <p className="topic-explorer-error" role="alert">{topicsError}</p>}

      {!topicId && !topicsLoading && !topicsError && (
        <>
          <p className="topic-explorer-hint">
            {availableTopics.length === 0
              ? 'Нет тем, соответствующих запросу'
              : `Показано ${Math.min(30, availableTopics.length)} из ${availableTopics.length}`}
          </p>
          <div className="topic-explorer-topic-list" role="list" aria-label="Список тем">
            {availableTopics.slice(0, 30).map((topic) => (
              <button
                className="topic-explorer-topic"
                type="button"
                role="listitem"
                key={topic.topic_id}
                onClick={() => chooseTopic(topic)}
                title={topic.topic_name}
              >
                <span>{topic.topic_name}</span>
                <small>{topic.article_count} статей</small>
              </button>
            ))}
          </div>
        </>
      )}

      {selectedTopic && (
        <div className="topic-explorer-picked">
          <strong>{selectedTopic.topic_name}</strong>
          <small>ID: {selectedTopic.topic_id}</small>
        </div>
      )}

      <div className="topic-explorer-switch" role="group" aria-label="Тип результатов">
        <button
          type="button"
          className={resultKind === 'authors' ? 'selected' : ''}
          onClick={() => setResultKind('authors')}
        >
          Авторы
        </button>
        <button
          type="button"
          className={`${resultKind === 'clusters' ? 'selected' : ''} ${
            !topicId ? 'is-disabled' : ''
          }`}
          disabled={!topicId}
          onClick={() => setResultKind('clusters')}
        >
          Кластеры
        </button>
      </div>

      {resultKind === 'authors' ? (
        <>
          <p className="topic-explorer-hint">
            {topicId
              ? 'Авторы публикаций с выбранной темой.'
              : 'Тема не выбрана — показаны авторы по всем темам с учётом фильтров.'}
          </p>
          <label className="topic-explorer-label" htmlFor="topic-authors-query">
            Имя автора
          </label>
          <input id="topic-authors-query" type="search" value={authorQuery}
            placeholder="Введите часть имени..."
            onChange={(event) => { setAuthorQuery(event.target.value); setAuthorPage(0); }} />

          <label className="topic-explorer-label" htmlFor="topic-organization-query">
            Организация
          </label>
          <input id="topic-organization-query" type="search"
            value={organizationQuery} placeholder="Университет или институт..."
            onChange={(event) => { setOrganizationQuery(event.target.value); setAuthorPage(0); }} />

          <label className="topic-explorer-label" htmlFor="topic-min-articles">
            Минимум публикаций
          </label>
          <input id="topic-min-articles" type="number" min="1" max="10000"
            value={minArticles}
            onChange={(event) => {
              setMinArticles(Math.min(10000,
                Math.max(1, Math.floor(Number(event.target.value) || 1))));
              setAuthorPage(0);
            }} />

          <div className="topic-explorer-filter-grid">
            <label className="topic-explorer-label" htmlFor="topic-year-from">
              Год публикации от
              <input
                id="topic-year-from"
                type="number"
                min="1900"
                max="2100"
                step="1"
                placeholder="Любой"
                value={yearFrom}
                onChange={(event) => {
                  // FIX: не нормализуем на каждый символ — храним как введено.
                  setYearFrom(event.target.value);
                  setAuthorPage(0);
                }}
                onBlur={() => {
                  const parsed = parseYear(yearFrom);
                  setYearFrom(parsed === '' ? '' : String(clampYear(parsed)));
                }}
              />
            </label>
            <label className="topic-explorer-label" htmlFor="topic-year-to">
              Год публикации до
              <input
                id="topic-year-to"
                type="number"
                min="1900"
                max="2100"
                step="1"
                placeholder="Любой"
                value={yearTo}
                onChange={(event) => {
                  setYearTo(event.target.value);
                  setAuthorPage(0);
                }}
                onBlur={() => {
                  const parsed = parseYear(yearTo);
                  setYearTo(parsed === '' ? '' : String(clampYear(parsed)));
                }}
              />
            </label>
          </div>
          {invalidYears && <p className="topic-explorer-error" role="alert">
            Начальный год не может быть больше конечного.
          </p>}

          {/* FIX: релевантность темы доступна только при выбранной теме. */}
          <label className="topic-explorer-label" htmlFor="topic-min-score">
            Минимальная релевантность темы публикации (0–1)
          </label>
          <input
            id="topic-min-score"
            type="number"
            min="0"
            max="1"
            step="0.05"
            value={scoreDisabled ? '' : minTopicScore}
            disabled={scoreDisabled}
            placeholder={scoreDisabled ? '(для изменения выберите тему)' : undefined}
            title={scoreDisabled ? 'Сначала выберите тему' : undefined}
            onChange={(event) => {
              setMinTopicScore(Math.min(1, Math.max(0, Number(event.target.value) || 0)));
              setAuthorPage(0);
            }}
          />

          <label className="topic-explorer-label" htmlFor="topic-min-collabs">
            Минимум соавторов (по связям графа)
          </label>
          <input
            id="topic-min-collabs"
            type="number"
            min="0"
            max="1000000"
            value={minCollaborators}
            // FIX: при фокусе выделяем 0, чтобы первое нажатие заменяло его.
            onFocus={(event) => event.target.select()}
            onChange={(event) => {
              setMinCollaborators(Math.min(1000000, Math.max(0,
                Math.trunc(Number(event.target.value) || 0))));
              setAuthorPage(0);
            }}
          />

          <label className="topic-explorer-sort" htmlFor="topic-author-sort">
            Сортировка авторов
            <select id="topic-author-sort" value={authorSort} onChange={(event) => {
              setAuthorSort(event.target.value as 'articles' | 'recent' | 'name');
              setAuthorPage(0);
            }}>
              <option value="articles">По числу публикаций</option>
              <option value="recent">По году последней публикации</option>
              <option value="name">По имени</option>
            </select>
          </label>

          {authorsLoading && <p className="topic-explorer-hint">Поиск авторов...</p>}
          {authorsError && <p className="topic-explorer-error" role="alert">{authorsError}</p>}
          {!authorsLoading && !authorsError && authorsPage && (
            <>
              <p className="topic-explorer-count">
                Страница {authorPage + 1} · авторов на странице: {authorsPage.items.length}
              </p>
              <div className="topic-explorer-result-list">
                {authorsPage.items.map((author) => (
                  <div className="topic-explorer-author" key={author.author_id}>
                    <div>
                      <strong>{author.name}</strong>
                      <small>ID {author.author_id} · публикаций по фильтрам: {author.article_count}
                        {author.last_year !== null && ` · последний год в выборке: ${author.last_year}`}</small>
                      {author.institution_name && <small>{author.institution_name}</small>}
                    </div>
                    <button type="button" onClick={() => onAuthorChoose(author.author_id)}>
                      Найти
                    </button>
                  </div>
                ))}
              </div>
              {authorsPage.items.length === 0 && (
                <p className="topic-explorer-hint">По выбранным фильтрам авторов нет.</p>
              )}
              <div className="topic-explorer-pagination">
                <button type="button" disabled={authorPage === 0}
                  onClick={() => setAuthorPage((page) => page - 1)}>Назад</button>
                <button type="button" disabled={!authorsPage.has_more}
                  onClick={() => setAuthorPage((page) => page + 1)}>Дальше</button>
              </div>
            </>
          )}
        </>
      ) : (
        <>
          <label className="topic-explorer-label" htmlFor="topic-min-members">
            Минимум участников в кластере
          </label>
          <input id="topic-min-members" type="number" min="1"
            value={minMembers}
            onChange={(event) => setMinMembers(
              Math.max(1, Math.floor(Number(event.target.value) || 1))
            )} />
          <label className="topic-explorer-label" htmlFor="topic-min-weight">
            Минимальный вес выбранной темы в кластере
          </label>
          <input id="topic-min-weight" type="number" min="0" step="0.1"
            value={minTopicWeight}
            onFocus={(event) => event.target.select()}
            onChange={(event) => setMinTopicWeight(Math.max(0,
              Number(event.target.value) || 0))} />
          <p className="topic-explorer-hint">
            Вес — суммарная тематическая релевантность публикаций кластера, не процент.
          </p>
          <label className="topic-explorer-sort">
            Сортировка
            <select value={sortBy} onChange={(event) =>
              setSortBy(event.target.value as 'size' | 'id' | 'weight')}>
              <option value="size">По количеству участников</option>
              <option value="weight">По весу выбранной темы</option>
              <option value="id">По ID</option>
            </select>
          </label>
          {clustersLoading && <p className="topic-explorer-hint">Поиск кластеров...</p>}
          {clustersError && <p className="topic-explorer-error" role="alert">{clustersError}</p>}
          {!clustersLoading && !clustersError && (
            <>
              <p className="topic-explorer-count">Найдено кластеров: {clusters.length}</p>
              <div className="topic-explorer-result-list">
                {clusters.slice(0, 30).map((cluster) => {
                  const expanded = expandedIds.has(cluster.community_id);
                  const maxShown = expanded ? 50 : 3;
                  return (
                    <article className="topic-explorer-cluster" key={cluster.community_id}>
                      <button className="topic-explorer-cluster-title" type="button"
                        onClick={() => toggleCluster(cluster.community_id)} aria-expanded={expanded}>
                        <span>Кластер #{cluster.community_id}</span>
                        <small>{cluster.member_count} участников {expanded ? '−' : '+'}</small>
                      </button>
                      <p className="topic-explorer-hint topic-explorer-cluster-stats">
                        Вес темы: {cluster.topic_weight.toFixed(2)} · публикаций: {cluster.topic_article_count}
                      </p>
                      {expanded && (
                        <div className="topic-explorer-cluster-members">
                          {(cluster.authors ?? []).slice(0, maxShown).map((author) => (
                            <button key={author.author_id} type="button"
                              onClick={() => onAuthorChoose(author.author_id)}>
                              {author.name} <small>#{author.author_id}</small>
                            </button>
                          ))}
                          {cluster.authors.length > maxShown && (
                            <p className="topic-explorer-hint">
                              Показаны первые {maxShown} из {cluster.authors.length} участников
                            </p>
                          )}
                        </div>
                      )}
                    </article>
                  );
                })}
              </div>
              {clusters.length > 30 && (
                <p className="topic-explorer-hint">Показаны первые 30 кластеров.</p>
              )}
              {!clusters.length && (
                <p className="topic-explorer-hint">По выбранной теме и фильтрам кластеров нет.</p>
              )}
            </>
          )}
        </>
      )}
    </section>
  );
}
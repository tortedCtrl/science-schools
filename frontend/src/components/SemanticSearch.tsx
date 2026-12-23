import { useId, useState, type FormEvent } from 'react';
import type { useSemanticSearch } from '../hooks/useSemanticSearch';

type Props = ReturnType<typeof useSemanticSearch> & {
  onAuthorChoose: (id: number) => void;
  focusedAuthorId: string | null;
  visibleAuthorCount: number;
  matchedAuthorCount: number;
};

export function SemanticSearch({
  state,
  search,
  clear,
  onAuthorChoose,
  focusedAuthorId,
  visibleAuthorCount,
  matchedAuthorCount,
}: Props) {
  const id = useId();
  const [query, setQuery] = useState('');
  const [threshold, setThreshold] = useState('');
  const [validationError, setValidationError] = useState('');
  const ready = state.status === 'ready' ? state.result : null;

  function submit(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    const text = query.trim();
    if (new TextEncoder().encode(text).length > 1024) {
      setValidationError('Сократите запрос до 1024 байт.');
      return;
    }
    if (!text) return;
    setValidationError('');
    void search(text, threshold === '' ? undefined : Number(threshold));
  }

  return (
    <section className="panel-section semantic-search" aria-labelledby={id}>
      <h3 id={id}>Поиск по аннотациям</h3>
      <form onSubmit={submit}>
        <div className="form-group">
          <label htmlFor={`${id}-query`}>Тема исследования</label>
          <input
            id={`${id}-query`}
            type="text"
            value={query}
            onChange={(event) => {
              setQuery(event.target.value);
              setValidationError('');
            }}
            placeholder="Например, анализ медицинских изображений"
            required
          />
        </div>
        <div className="form-group">
          <label htmlFor={`${id}-threshold`}>Минимальное сходство</label>
          <input
            id={`${id}-threshold`}
            type="number"
            min={-1}
            max={1}
            step="any"
            value={threshold}
            onChange={(event) => setThreshold(event.target.value)}
            placeholder="Без порога"
          />
        </div>
        <div className="panel-actions">
          <button type="submit" className="btn-submit" disabled={!query.trim()}>
            Найти статьи
          </button>
          {state.status !== 'idle' && (
            <button type="button" className="btn-submit" onClick={clear}>
              {state.status === 'loading' ? 'Отменить' : 'Очистить'}
            </button>
          )}
        </div>
      </form>
      {validationError && <p role="alert">{validationError}</p>}
      {state.status === 'error' && <p role="alert">{state.message}</p>}
      {state.status === 'loading' && <p role="status">Ищем похожие аннотации…</p>}
      {ready && (
        <>
          <p role="status">
            {ready.articles.length === 0
              ? 'Подходящих аннотаций не найдено.'
              : `Статей в выдаче — ${ready.articles.length}. Сообществ — ${ready.total_communities}.`}
            {ready.articles.length > 0 && (
              matchedAuthorCount > 0
                ? ` На графе подсвечено авторов — ${visibleAuthorCount} из ${matchedAuthorCount}.`
                : ' Авторы этих статей отсутствуют в графе.'
            )}
          </p>
          {ready.articles.length > 0 && (
            <ol>
              {ready.articles.map((article) => (
                <li key={article.article_id}>
                  <details>
                    <summary>{article.title || article.article_id}</summary>
                    <p>Косинусное сходство {article.similarity.toLocaleString('ru', {
                      maximumFractionDigits: 3,
                    })}</p>
                    <p>{article.abstract}</p>
                  </details>
                  <div className="semantic-authors">
                    {article.authors?.length ? article.authors.map((author) => (
                      <button
                        type="button"
                        key={author.id}
                        aria-pressed={focusedAuthorId === String(author.id)}
                        title="Показать автора на графе"
                        onClick={() => onAuthorChoose(author.id)}
                      >
                        {author.name || `Автор №${author.id}`}
                      </button>
                    )) : <span>Нет данных об авторах</span>}
                  </div>
                </li>
              ))}
            </ol>
          )}
        </>
      )}
    </section>
  );
}

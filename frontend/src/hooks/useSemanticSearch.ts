import { isAxiosError } from 'axios';
import { useCallback, useEffect, useRef, useState } from 'react';
import { api } from '../api';
import type { AlgorithmMode } from '../types';

interface SemanticSearchResult {
  algorithm: AlgorithmMode;
  articles: {
    article_id: string;
    authors: { id: number; name: string }[];
    title: string;
    abstract: string;
    similarity: number;
  }[];
  communities: {
    community_id: number;
    matched_author_ids: number[];
    matched_article_count: number;
  }[];
  total_communities: number;
}

type SearchState =
  | { status: 'idle' | 'loading' }
  | { status: 'error'; message: string }
  | { status: 'ready'; result: SemanticSearchResult };

export function useSemanticSearch(algorithm: AlgorithmMode) {
  const request = useRef<AbortController | null>(null);
  const [state, setState] = useState<SearchState>({ status: 'idle' });

  useEffect(() => () => request.current?.abort(), []);

  const clear = useCallback(() => {
    request.current?.abort();
    request.current = null;
    setState({ status: 'idle' });
  }, []);

  const search = async (q: string, minSimilarity?: number) => {
    request.current?.abort();
    const controller = new AbortController();
    request.current = controller;
    setState({ status: 'loading' });
    try {
      const { data } = await api.get<SemanticSearchResult>('/search/semantic', {
        params: { q, algorithm, min_similarity: minSimilarity },
        signal: controller.signal,
      });
      if (!controller.signal.aborted) {
        setState({ status: 'ready', result: data });
      }
    } catch (error) {
      if (!controller.signal.aborted) {
        const unavailable = isAxiosError(error) && error.response?.status === 503;
        setState({
          status: 'error',
          message: unavailable
            ? 'Модель семантического поиска недоступна.'
            : 'Не удалось выполнить поиск по аннотациям. Повторите попытку.',
        });
      }
    } finally {
      if (request.current === controller) request.current = null;
    }
  };

  return { state, search, clear };
}

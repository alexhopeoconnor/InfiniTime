#!/usr/bin/env bash
# Literal reader for the ignored repository-root .env.local.
#
# Entrypoint scripts source this file and then call:
#   elixir_load_local_env "$repository_root" || exit 1
#
# The data file is parsed, never sourced or evaluated. Values are literal:
# there is no parameter expansion, command substitution, globbing, or escape
# processing. Only the allowlisted ELIXIR_* names below are accepted, so a
# local file cannot alter PATH, loader preloads, builder pins, or shell state.
# The inherited environment wins over the file; both are exported to child
# processes. Callers apply command-line options after this function returns.

elixir_local_env_allowed=(
  ELIXIR_HR_ADDRESS
  ELIXIR_HR_DATA_DIR
  ELIXIR_ITD_CACHE_DIR
  ELIXIR_ITD_CONFIG_DIR
  ELIXIR_ITD_RUN_DIR
)

_elixir_local_env_allowed() {
  local candidate="$1" allowed
  for allowed in "${elixir_local_env_allowed[@]}"; do
    [[ "$candidate" == "$allowed" ]] && return 0
  done
  return 1
}

_elixir_local_env_error() {
  local file="$1" line="$2" message="$3"
  if [[ -n "$line" ]]; then
    printf 'local-env: %s:%s: %s\n' "$file" "$line" "$message" >&2
  else
    printf 'local-env: %s: %s\n' "$file" "$message" >&2
  fi
}

elixir_load_local_env() {
  local root="${1:-}"
  if [[ -z "$root" ]]; then
    printf 'local-env: repository root is required\n' >&2
    return 2
  fi

  local file="$root/.env.local"
  if [[ ! -e "$file" ]]; then
    return 0
  fi
  if [[ ! -f "$file" ]]; then
    _elixir_local_env_error "$file" "" "not a regular file"
    return 1
  fi
  if [[ ! -r "$file" ]]; then
    _elixir_local_env_error "$file" "" "not readable"
    return 1
  fi

  local line number=0 key rest value seen=" "
  while IFS= read -r line || [[ -n "$line" ]]; do
    number=$((number + 1))
    line="${line%$'\r'}"
    line="${line#"${line%%[![:space:]]*}"}"
    [[ -z "$line" || "$line" == \#* ]] && continue

    if [[ "$line" == export[[:space:]]* ]]; then
      line="${line#export}"
      line="${line#"${line%%[![:space:]]*}"}"
    fi
    if [[ "$line" != *=* ]]; then
      _elixir_local_env_error "$file" "$number" "expected KEY=VALUE"
      return 1
    fi

    key="${line%%=*}"
    rest="${line#*=}"
    if [[ ! "$key" =~ ^[A-Za-z_][A-Za-z0-9_]*$ ]]; then
      _elixir_local_env_error "$file" "$number" "invalid variable name"
      return 1
    fi
    if ! _elixir_local_env_allowed "$key"; then
      _elixir_local_env_error "$file" "$number" "unsupported variable: $key"
      return 1
    fi
    if [[ "$seen" == *" $key "* ]]; then
      _elixir_local_env_error "$file" "$number" "duplicate variable: $key"
      return 1
    fi
    seen+="$key "

    rest="${rest#"${rest%%[![:space:]]*}"}"
    if [[ "$rest" == \'* ]]; then
      if [[ "$rest" =~ ^\'([^\']*)\'[[:space:]]*$ ]]; then
        value="${BASH_REMATCH[1]}"
      else
        _elixir_local_env_error "$file" "$number" "malformed single-quoted value"
        return 1
      fi
    elif [[ "$rest" == \"* ]]; then
      if [[ "$rest" =~ ^\"([^\"]*)\"[[:space:]]*$ ]]; then
        value="${BASH_REMATCH[1]}"
      else
        _elixir_local_env_error "$file" "$number" "malformed double-quoted value"
        return 1
      fi
    else
      value="${rest%"${rest##*[![:space:]]}"}"
    fi

    if [[ -n "${!key+x}" ]]; then
      export "$key"
      continue
    fi
    printf -v "$key" '%s' "$value"
    export "$key"
  done <"$file"
}

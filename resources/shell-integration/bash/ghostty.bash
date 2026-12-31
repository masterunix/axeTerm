# Parts of this script are based on Kitty's bash integration. Kitty is
# distributed under GPLv3, so this file is also distributed under GPLv3.
# The license header is reproduced below:
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <http://www.gnu.org/licenses/>.

# We need to be in interactive mode to proceed.
if [[ "$-" != *i* ]]; then builtin return; fi

# When automatic shell integration is active, we were started in POSIX
# mode and need to manually recreate the bash startup sequence.
if [ -n "$GHOSTTY_BASH_INJECT" ]; then
  # Store a temporary copy of our startup flags and unset these global
  # environment variables so we can safely handle reentrancy.
  builtin declare __ghostty_bash_flags="$GHOSTTY_BASH_INJECT"
  builtin unset ENV GHOSTTY_BASH_INJECT

  # Restore an existing ENV that was replaced by the shell integration code.
  if [[ -n "$GHOSTTY_BASH_ENV" ]]; then
    builtin export ENV=$GHOSTTY_BASH_ENV
    builtin unset GHOSTTY_BASH_ENV
  fi

  # Restore bash's default 'posix' behavior. Also reset 'inherit_errexit',
  # which doesn't happen as part of the 'posix' reset.
  builtin set +o posix
  builtin shopt -u inherit_errexit 2>/dev/null

  # Unexport HISTFILE if it was set by the shell integration code.
  if [[ -n "$GHOSTTY_BASH_UNEXPORT_HISTFILE" ]]; then
    builtin export -n HISTFILE
    builtin unset GHOSTTY_BASH_UNEXPORT_HISTFILE
  fi

  # Manually source the startup files. See INVOCATION in bash(1) and
  # run_startup_files() in shell.c in the Bash source code.
  if builtin shopt -q login_shell; then
    if [[ $__ghostty_bash_flags != *"--noprofile"* ]]; then
      [ -r /etc/profile ] && builtin source "/etc/profile"
      for __ghostty_rcfile in "$HOME/.bash_profile" "$HOME/.bash_login" "$HOME/.profile"; do
        [ -r "$__ghostty_rcfile" ] && {
          builtin source "$__ghostty_rcfile"
          break
        }
      done
    fi
  else
    if [[ $__ghostty_bash_flags != *"--norc"* ]]; then
      # The location of the system bashrc is determined at bash build
      # time via -DSYS_BASHRC and can therefore vary across distros:
      #  Arch, Debian, Ubuntu use /etc/bash.bashrc
      #  Fedora uses /etc/bashrc sourced from ~/.bashrc instead of SYS_BASHRC
      #  Void Linux uses /etc/bash/bashrc
      #  Nixos uses /etc/bashrc
      for __ghostty_rcfile in /etc/bash.bashrc /etc/bash/bashrc /etc/bashrc; do
        [ -r "$__ghostty_rcfile" ] && {
          builtin source "$__ghostty_rcfile"
          break
        }
      done
      if [[ -z "$GHOSTTY_BASH_RCFILE" ]]; then GHOSTTY_BASH_RCFILE="$HOME/.bashrc"; fi
      [ -r "$GHOSTTY_BASH_RCFILE" ] && builtin source "$GHOSTTY_BASH_RCFILE"
    fi
  fi

  builtin unset __ghostty_rcfile
  builtin unset __ghostty_bash_flags
  builtin unset GHOSTTY_BASH_RCFILE
fi

# Add Ghostty binary to PATH if the path feature is enabled
if [[ "$GHOSTTY_SHELL_FEATURES" == *"path"* && -n "$AXETERM_BIN_DIR" ]]; then
  if [[ ":$PATH:" != *":$AXETERM_BIN_DIR:"* ]]; then
    export PATH="$PATH:$AXETERM_BIN_DIR"
  fi
fi

# Sudo
if [[ "$GHOSTTY_SHELL_FEATURES" == *"sudo"* && -n "$TERMINFO" ]]; then
  # Wrap `sudo` command to ensure Ghostty terminfo is preserved.
  #
  # This approach supports wrapping a `sudo` alias, but the alias definition
  # must come _after_ this function is defined. Otherwise, the alias expansion
  # will take precedence over this function, and it won't be wrapped.
  function sudo {
    builtin local sudo_has_sudoedit_flags="no"
    for arg in "$@"; do
      # Check if argument is '-e' or '--edit' (sudoedit flags)
      if [[ "$arg" == "-e" || $arg == "--edit" ]]; then
        sudo_has_sudoedit_flags="yes"
        builtin break
      fi
      # Check if argument is neither an option nor a key-value pair
      if [[ "$arg" != -* && "$arg" != *=* ]]; then
        builtin break
      fi
    done
    if [[ "$sudo_has_sudoedit_flags" == "yes" ]]; then
      builtin command sudo "$@"
    else
      builtin command sudo --preserve-env=TERMINFO "$@"
    fi
  }
fi

# SSH Integration
#
# Wrap `ssh` so that prompts and folders on the server are known here, too.
if [[ "$GHOSTTY_SHELL_FEATURES" == *ssh-axe* ]]; then
  function ssh() { "$AXETERM_CTL" ssh "$@"; }
fi

# This is set to 1 when we're executing a command so that we don't
# send prompt marks multiple times.
_ghostty_executing=""

function __ghostty_precmd() {
  local ret="${1:-$?}"
  # axeTerm: without promptvars PS0 calls nobody who could take our marks off again, so they are only put back when somebody else did that.
  if ! builtin shopt -q promptvars && [[ "$PS1" != *'133;P;k=i'* ]]; then _ghostty_executing=""; fi
  if test "$_ghostty_executing" != "0"; then
    _GHOSTTY_SAVE_PS1="$PS1"
    _GHOSTTY_SAVE_PS2="$PS2"

    # Use 133;P (not 133;A) inside PS1 to avoid fresh-line behavior on
    # readline redraws (e.g., vi mode switches, Ctrl-L). The initial
    # 133;A with fresh-line is emitted once via printf below.
    PS1='\[\e]133;P;k=i\a\]'$PS1'\[\e]133;B\a\]'
    PS2='\[\e]133;P;k=s\a\]'$PS2'\[\e]133;B\a\]'

    # Bash doesn't redraw the leading lines in a multiline prompt so we mark
    # the start of each line (after each newline) as a secondary prompt. This
    # correctly handles multiline prompts by setting the first to primary and
    # the subsequent lines to secondary.
    #
    # We only replace the \n prompt escape, not literal newlines ($'\n'),
    # because literal newlines may appear inside $(...) command substitutions
    # where inserting escape sequences would break shell syntax.
    if [[ "$PS1" == *"\n"* ]]; then
      PS1="${PS1//\\n/\\n$'\\[\\e]133;P;k=s\\a\\]'}"
    fi

    # Cursor
    if [[ "$GHOSTTY_SHELL_FEATURES" == *"cursor"* ]]; then
      builtin local cursor=5  # blinking bar
      [[ "$GHOSTTY_SHELL_FEATURES" == *"cursor:steady"* ]] && cursor=6  # steady bar

      [[ "$PS1" != *"\[\e[${cursor} q\]"* ]] && PS1=$PS1"\[\e[${cursor} q\]"
      [[ "$PS0" != *'\[\e[0 q\]'* ]] && PS0=$PS0'\[\e[0 q\]' # reset
    fi

    # Title (working directory)
    if [[ "$GHOSTTY_SHELL_FEATURES" == *"title"* ]]; then
      PS1=$PS1'\[\e]2;\w\a\]'
    fi
  fi

  if test "$_ghostty_executing" != ""; then
    # End of current command. Report its status.
    builtin printf "\e]133;D;%s;aid=%s\a" "$ret" "$BASHPID"
  fi

  # Fresh line and start of prompt. When ble.sh is active, emit 133;P instead
  # of 133;A because ble.sh maintains its own cursor position tracking. 133;A's
  # cursor movement (CR+LF when not at column 0) is invisible to ble.sh and
  # desyncs its position state, causing display artifacts like duplicate
  # prompts. See: https://github.com/akinomyoga/ble.sh/issues/684
  if [[ -n "${BLE_VERSION-}" ]]; then
    builtin printf "\e]133;P;k=i\a"
  else
    builtin printf "\e]133;A;redraw=last;cl=line;aid=%s\a" "$BASHPID"
  fi

  # unfortunately bash provides no hooks to detect cwd changes
  # in particular this means cwd reporting will not happen for a
  # command like cd /test && cat. PS0 is evaluated before cd is run.
  # axeTerm: at every prompt, because a program may have reported a folder of its own.
  if true; then
    # Remove control bytes from the hostname and directory before sending
    # them. A directory name that contains a raw ESC or BEL byte could
    # otherwise end our OSC 7 early and start a sequence of its own, such
    # as an OSC 52 clipboard write. Backslashes are safe here because
    # printf only expands escapes in the format string, not in %s values.
    builtin printf "\e]7;kitty-shell-cwd://%s%s\a" "${HOSTNAME//[[:cntrl:]]/}" "${PWD//[[:cntrl:]]/}"
  fi

  # axeTerm: the jobs left suspended or in the background, so that it can ask before it ends them. The prompt escape
  # with their number (since 4.4) saves a process at every prompt.
  builtin local left='\j'
  if (( BASH_VERSINFO[0] * 100 + BASH_VERSINFO[1] >= 404 )); then left=${left@P}; fi
  if [[ "$left" == 0 ]]; then left=; else left=$(builtin jobs -p); left=${left//$'\n'/,}; fi
  if [[ "$left" != "${_axeterm_jobs-}" ]]; then
    _axeterm_jobs=$left
    builtin printf "\e]7717;jobs;%s\a" "$left"
  fi

  _ghostty_executing=0
}

function __ghostty_preexec() {
  builtin local cmd="$1"

  PS1="$_GHOSTTY_SAVE_PS1"
  PS2="$_GHOSTTY_SAVE_PS2"

  # Title (current command)
  if [[ -n $cmd && "$GHOSTTY_SHELL_FEATURES" == *"title"* ]]; then
    builtin printf "\e]2;%s\a" "${cmd//[[:cntrl:]]/}"
  fi

  # End of input, start of output. axeTerm: with the command, or it had to be read off the screen, where lines are cut and tabs are spaces.
  # A mark of more than 2048 bytes is not taken at all, so a longer command goes ahead by itself.
  if (( ${#cmd} < 30000 )); then
    cmd=${cmd//%/%25} cmd=${cmd//;/%3B}
    cmd=${cmd//$'\n'/%0A} cmd=${cmd//$'\t'/%09}
    [[ "$cmd" == *[[:cntrl:]]* ]] && cmd=
    builtin local LC_ALL=C # bytes from here on
    if (( ${#cmd} >= 1900 )); then builtin printf "\e]7717;command;%s\a" "$cmd"; cmd=; fi
  else
    cmd=
  fi
  builtin printf "\e]133;C;%s\a" "${cmd:+cmdline_url=$cmd}"
  _ghostty_executing=1
}

if (( BASH_VERSINFO[0] > 4 || (BASH_VERSINFO[0] == 4 && BASH_VERSINFO[1] >= 4) )); then
  # axeTerm: the last entry of the history is this command only if it was not there at the prompt. Some are kept out of it
  # (HISTCONTROL, HISTIGNORE), and there may be no history at all: the command runs all the same.
  if (( BASH_VERSINFO[0] > 5 || (BASH_VERSINFO[0] == 5 && BASH_VERSINFO[1] >= 3) )); then
    builtin eval '__axeterm_entry() { _axeterm_entry=${ LC_ALL=C HISTTIMEFORMAT="" builtin history 1; }; }' # no process for it
  else
    __axeterm_entry() { _axeterm_entry=$(LC_ALL=C HISTTIMEFORMAT='' builtin history 1); }
  fi
  __ghostty_preexec_hook() {
    builtin local before="${_axeterm_entry-}" cmd=
    __axeterm_entry
    [[ "$_axeterm_entry" != "$before" ]] && cmd="${_axeterm_entry#*[[:digit:]][* ] }"  # remove leading history number
    __ghostty_preexec "$cmd"
  }

  # axeTerm: what is written from here on is not from the command, but from whatever is done at every prompt
  __axeterm_ended() { builtin printf '\e]7717;end\a'; }

  # Bash 5.1+ restores the command status for each PROMPT_COMMAND array entry.
  # Scalar values need to save and restore it before existing commands run.
  __ghostty_restore_status() {
    builtin return "$1"
  }

  __ghostty_hook() {
    builtin local ret="${__ghostty_status:-$?}"
    builtin unset __ghostty_status
    __ghostty_precmd "$ret"

    __axeterm_entry

    # Append preexec hook to PS0 if not already present.
    # Use function substitution in 5.3+, otherwise command substitution.
    # axeTerm: without promptvars neither is done, but shown. Then there is only the mark itself.
    # shellcheck disable=SC2016
    builtin local call='$(__ghostty_preexec_hook >/dev/tty)' mark='\e]133;C;\a'
    # shellcheck disable=SC2016
    if (( BASH_VERSINFO[0] > 5 || (BASH_VERSINFO[0] == 5 && BASH_VERSINFO[1] >= 3) )); then call='${ __ghostty_preexec_hook; }'; fi
    if builtin shopt -q promptvars; then
      PS0="${PS0//"$mark"/}"
      [[ "$PS0" == *"__ghostty_preexec_hook"* ]] || PS0+="$call"
    else
      PS0="${PS0//"$call"/}"
      [[ "$PS0" == *"$mark"* ]] || PS0+="$mark"
    fi
  }

  # Append our hook to PROMPT_COMMAND, preserving its existing type. Array
  # entries receive their command's status directly, while scalar values
  # need a leading status capture before existing commands run.
  #
  # The 2>/dev/null suppresses "command not found" in subshells that inherit
  # PROMPT_COMMAND without the function definitions. This also silences any
  # errors from inside our hooks, but those are all terminal escape sequences
  # and non-actionable.
  # shellcheck disable=SC2128,SC2178,SC2179
  if [[ "${PROMPT_COMMAND[*]:-}" != *"__ghostty_hook 2>/dev/null"* ]]; then
    if [[ -z "${PROMPT_COMMAND[*]}" ]]; then
      if (( BASH_VERSINFO[0] > 5 || (BASH_VERSINFO[0] == 5 && BASH_VERSINFO[1] >= 1) )); then
        PROMPT_COMMAND=("__ghostty_hook 2>/dev/null")
      else
        PROMPT_COMMAND="__ghostty_hook 2>/dev/null"
      fi
    elif [[ $(builtin declare -p PROMPT_COMMAND 2>/dev/null) == "declare -a"* ]]; then
      # Before 5.1 only the first entry is run.
      if (( BASH_VERSINFO[0] > 5 || (BASH_VERSINFO[0] == 5 && BASH_VERSINFO[1] >= 1) )); then PROMPT_COMMAND=("__axeterm_ended 2>/dev/null" "${PROMPT_COMMAND[@]}"); fi
      PROMPT_COMMAND+=("__ghostty_hook 2>/dev/null")
    else
      PROMPT_COMMAND='__ghostty_status=$?;__axeterm_ended 2>/dev/null;if builtin declare -F __ghostty_restore_status >/dev/null;then __ghostty_restore_status "$__ghostty_status";else (exit "$__ghostty_status");fi;'"${PROMPT_COMMAND}"
      [[ "${PROMPT_COMMAND}" =~ (\;[[:space:]]*|$'\n')$ ]] || PROMPT_COMMAND+=";"
      PROMPT_COMMAND+="__ghostty_hook 2>/dev/null"
    fi
  fi
else
  builtin source "$(dirname -- "${BASH_SOURCE[0]}")/bash-preexec.sh"
  preexec_functions+=(__ghostty_preexec)
  precmd_functions+=(__ghostty_precmd)
fi

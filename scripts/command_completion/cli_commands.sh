#!/bin/bash

#
# Copyright (c) Huawei Technologies Co., Ltd. 2025. All rights reserved.
#

_ubse_mem_current_type() {
    local i last_t_idx=-1
    for ((i = COMP_CWORD - 1; i >= 2; i--)); do
        if [[ "${COMP_WORDS[i]}" == "-t" || "${COMP_WORDS[i]}" == "--type" ]]; then
            last_t_idx=$i
            break
        fi
    done
    if [[ ${last_t_idx} -ge 0 ]]; then
        local next_idx=$((last_t_idx + 1))
        if [[ ${next_idx} -lt ${COMP_CWORD} ]]; then
            echo "${COMP_WORDS[next_idx]}"
        fi
    fi
}

function _ubse_ssu_command_completion() {
    local cur=${COMP_WORDS[COMP_CWORD]}
    local cmd=${COMP_WORDS[COMP_CWORD-1]}

    if [[ ${COMP_CWORD} -eq 1 ]]; then
        COMPREPLY=( $(compgen -W 'display create delete attach detach' -- ${cur}) )
        return 0
    fi

    if [[ "${cmd}" == '--type' || "${cmd}" == '-t' ]]; then
        case ${COMP_WORDS[1]} in
            'display')
                COMPREPLY=( $(compgen -W 'alloc_summary alloc_detail' -- ${cur}) )
                return 0
            ;;
            'attach'|'detach')
                COMPREPLY=( $(compgen -W 'Linear Striped' -- ${cur}) )
                return 0
            ;;
            '*')
                return 0
            ;;
        esac
    fi

    if [[ ${COMP_WORDS[1]} == 'attach' ]] && [[ "${cmd}" == '--level' || "${cmd}" == '-l' ]]; then
        COMPREPLY=( $(compgen -W 'raid0 raid5' -- ${cur}) )
        return 0
    fi

    if [[ ${COMP_WORDS[1]} == 'attach' ]] && [[ "${cmd}" == '--chunk_size' || "${cmd}" == '-c' ]]; then
        COMPREPLY=( $(compgen -W '4K 16K 32K 64K 128K 256K 512K' -- ${cur}) )
        return 0
    fi

    if [[ ${COMP_WORDS[1]} == 'create' ]] && [[ "${cmd}" == '--lba' || "${cmd}" == '-l' ]]; then
        COMPREPLY=( $(compgen -W '512B 4K' -- ${cur}) )
        return 0
    fi

    if [[ ${COMP_WORDS[1]} == 'create' ]] && [[ "${cmd}" == '--strategy' || "${cmd}" == '-r' ]]; then
        COMPREPLY=( $(compgen -W 'Linear Striped' -- ${cur}) )
        return 0
    fi

    case ${COMP_WORDS[1]} in
        'display')
            if [[ "${cur}" == --* ]] ; then
                COMPREPLY=( $(compgen -W '--type --name' -- ${cur}) )
                return 0
            elif [[ "${cur}" == -* ]]; then
                COMPREPLY=( $(compgen -W '-t -n' -- ${cur}) )
                return 0
            fi
        ;;
        'create')
            if [[ "${cur}" == --* ]] ; then
                COMPREPLY=( $(compgen -W '--name --size --lba --ns_num --strategy' -- ${cur}) )
                return 0
            elif [[ "${cur}" == -* ]]; then
                COMPREPLY=( $(compgen -W '-n -s -l -m -r' -- ${cur}) )
                return 0
            fi
        ;;
        'delete')
            if [[ "${cur}" == --* ]] ; then
                COMPREPLY=( $(compgen -W '--name' -- ${cur}) )
                return 0
            elif [[ "${cur}" == -* ]]; then
                COMPREPLY=( $(compgen -W '-n' -- ${cur}) )
                return 0
            fi
        ;;
        'attach')
            if [[ "${cur}" == --* ]] ; then
                COMPREPLY=( $(compgen -W '--name --host_nqn --src_eid --type --dev_name --level --chunk_size' -- ${cur}) )
                return 0
            elif [[ "${cur}" == -* ]]; then
                COMPREPLY=( $(compgen -W '-n -q -e -t -d -l -c' -- ${cur}) )
                return 0
            fi
        ;;
        'detach')
            if [[ "${cur}" == --* ]] ; then
                COMPREPLY=( $(compgen -W '--name --host_nqn --type --dev_name' -- ${cur}) )
                return 0
            elif [[ "${cur}" == -* ]]; then
                COMPREPLY=( $(compgen -W '-n -q -t -d' -- ${cur}) )
                return 0
            fi
        ;;
        '*')
            return 0
        ;;
    esac

    return 0
}

function _ubse_commond_completion() {
    COMPREPLY=()

    local cur=${COMP_WORDS[COMP_CWORD]}
    local cmd=${COMP_WORDS[COMP_CWORD-1]}
    local prev=${COMP_WORDS[COMP_CWORD-2]}

commands='create display import delete check change remove detach attach'
    display_types='topo memory cluster cert node urma urma-qos process-mem'
    create_types='memory urma-qos'
    delete_types='memory urma-qos'
    check_types='memory'

    if [[ ${COMP_WORDS[0]} == *ubsectl-ssu ]]; then
        _ubse_ssu_command_completion
        return 0
    fi

    case "${cmd}" in
        *'ubsectl')
            COMPREPLY=( $(compgen -W "${commands}" -- $cur) )
            return 0
        ;;
        '*')
            return 0
        ;;
    esac

    if [[ "${prev}" == *ubsectl ]]; then
        case "${cmd}" in
            'display')
                COMPREPLY=( $(compgen -W "${display_types}" -- ${cur}) )
                return 0
            ;;
            'import')
                COMPREPLY=( $(compgen -W 'cert' -- ${cur}) )
                return 0
            ;;
            'change'|'remove')
                COMPREPLY=( $(compgen -W 'cert memory process-mem' -- ${cur}) )
                return 0
            ;;
            'check')
                COMPREPLY=( $(compgen -W "${check_types}" -- ${cur}) )
                return 0
            ;;
            'create')
                COMPREPLY=( $(compgen -W "${create_types}" -- ${cur}) )
                return 0
            ;;
            'delete')
                COMPREPLY=( $(compgen -W "${delete_types}" -- ${cur}) )
                return 0
            ;;
            'detach'|'attach')
                COMPREPLY=( $(compgen -W 'memory' -- ${cur}) )
                return 0
            ;;
            '*')
                return 0
            ;;
        esac
    fi

    if [[ "${cur}" == --* ]] ; then
        case ${COMP_WORDS[1]} in
            'display')
                case ${COMP_WORDS[2]} in
                    'memory')
                        if [[ "$(_ubse_mem_current_type)" == "numa_status" ]]; then
                            COMPREPLY=( $(compgen -W '--all' -- ${cur}) )
                            return 0
                        fi
                        COMPREPLY=( $(compgen -W '--type --borrow-type --name' -- ${cur}) )
                        return 0
                    ;;
                    'process-mem')
                        COMPREPLY=( $(compgen -W '--type' -- ${cur}) )
                        return 0
                    ;;
                    'topo')
                        COMPREPLY=( $(compgen -W '--type' -- ${cur}) )
                        return 0
                    ;;
                    'node')
                        COMPREPLY=( $(compgen -W '--node' -- ${cur}) )
                        return 0
                    ;;
                    'urma')
                        COMPREPLY=( $(compgen -W '--node --dev' -- ${cur}) )
                        return 0
                    ;;
                    'urma-qos')
                        COMPREPLY=( $(compgen -W '--node' -- ${cur}) )
                        return 0
                    ;;
                    'cluster')
                        COMPREPLY=( $(compgen -W '--global' -- ${cur}) )
                        return 0
                    ;;
                    '*')
                        return 0
                    ;;
                esac
            ;;

            'import')
                case ${COMP_WORDS[2]} in
                    'cert')
                        COMPREPLY=( $(compgen -W '--server-cert-file --ca-cert-file --server-key-file --ca-crl-file' -- ${cur}) )
                        return 0
                    ;;
                    '*')
                        return 0
                    ;;
                esac
            ;;

            'change')
                case ${COMP_WORDS[2]} in
                    'cert')
                        COMPREPLY=( $(compgen -W '--ca-crl-file' -- ${cur}) )
                        return 0
                    ;;
                    'memory'|'process-mem')
                        COMPREPLY=( $(compgen -W '--pid --evict-thresh --target-evict-thresh --reclaim-thresh --size --src-numa' -- ${cur}) )
                        return 0
                    ;;
                    '*')
                        return 0
                    ;;
                esac
            ;;

            'remove')
                case ${COMP_WORDS[2]} in
                    'memory'|'process-mem')
                        COMPREPLY=( $(compgen -W '--pid' -- ${cur}) )
                        return 0
                    ;;
                    '*')
                        return 0
                    ;;
                esac
            ;;

            'create')
                case ${COMP_WORDS[2]} in
                    'memory')
                        COMPREPLY=( $(compgen -W '--type --link-id --size --name --region' -- ${cur}) )
                        return 0
                    ;;
                    'urma-qos')
                        COMPREPLY=( $(compgen -W '--pri --cir --node' -- ${cur}) )
                        return 0
                    ;;
                    '*')
                        return 0
                    ;;
                esac
            ;;

            'delete')
                case ${COMP_WORDS[2]} in
                    'memory')
                        COMPREPLY=( $(compgen -W '--name --type' -- ${cur}) )
                        return 0
                    ;;
                    'urma-qos')
                        COMPREPLY=( $(compgen -W '--node' -- ${cur}) )
                        return 0
                    ;;
                    '*')
                        return 0
                    ;;
                esac
            ;;

            'attach')
                case ${COMP_WORDS[2]} in
                    'memory')
                        COMPREPLY=( $(compgen -W '--name' -- ${cur}) )
                        return 0
                    ;;
                    '*')
                        return 0
                    ;;
                esac
            ;;

            'detach')
                case ${COMP_WORDS[2]} in
                    'memory')
                        COMPREPLY=( $(compgen -W '--name' -- ${cur}) )
                        return 0
                    ;;
                    '*')
                        return 0
                    ;;
                esac
            ;;
            '*')
                return 0
            ;;
        esac
        return 0

    elif [[ "${cur}" == -* ]]; then
        case ${COMP_WORDS[1]} in
            'display')
                case ${COMP_WORDS[2]} in
                    'memory')
                        if [[ "$(_ubse_mem_current_type)" == "numa_status" ]]; then
                            COMPREPLY=( $(compgen -W '-a' -- ${cur}) )
                            return 0
                        fi
                        COMPREPLY=( $(compgen -W '-t -n -bt' -- ${cur}) )
                        return 0
                    ;;
                    'process-mem')
                        COMPREPLY=( $(compgen -W '-t' -- ${cur}) )
                        return 0
                    ;;
                    'topo')
                        COMPREPLY=( $(compgen -W '-t' -- ${cur}) )
                        return 0
                    ;;
                    'node')
                        COMPREPLY=( $(compgen -W '-n' -- ${cur}) )
                        return 0
                    ;;
                    'urma')
                        COMPREPLY=( $(compgen -W '-n -d' -- ${cur}) )
                        return 0
                    ;;
                    'urma-qos')
                        COMPREPLY=( $(compgen -W '-n' -- ${cur}) )
                        return 0
                    ;;
                    'cluster')
                        COMPREPLY=( $(compgen -W '-g' -- ${cur}) )
                        return 0
                    ;;
                    '*')
                        return 0
                    ;;
                esac
            ;;

            'import')
                case ${COMP_WORDS[2]} in
                    'cert')
                        COMPREPLY=( $(compgen -W '-s -c -k -l' -- ${cur}) )
                        return 0
                    ;;
                    '*')
                        return 0
                    ;;
                esac
            ;;

            'change')
                case ${COMP_WORDS[2]} in
                    'cert')
                        COMPREPLY=( $(compgen -W '-l' -- ${cur}) )
                        return 0
                    ;;
                    'memory'|'process-mem')
                        COMPREPLY=( $(compgen -W '-p -e -t -r -s -sn' -- ${cur}) )
                        return 0
                    ;;
                    '*')
                        return 0
                    ;;
                esac
            ;;

            'remove')
                case ${COMP_WORDS[2]} in
                    'memory'|'process-mem')
                        COMPREPLY=( $(compgen -W '-p' -- ${cur}) )
                        return 0
                    ;;
                    '*')
                        return 0
                    ;;
                esac
            ;;

            'create')
                case ${COMP_WORDS[2]} in
                    'memory')
                        COMPREPLY=( $(compgen -W '-t -l -s -n -r' -- ${cur}) )
                        return 0
                    ;;
                    'urma-qos')
                        COMPREPLY=( $(compgen -W '-p -c -n' -- ${cur}) )
                        return 0
                    ;;
                    '*')
                        return 0
                    ;;
                esac
            ;;

            'delete')
                case ${COMP_WORDS[2]} in
                    'memory')
                        COMPREPLY=( $(compgen -W '-n -t' -- ${cur}) )
                        return 0
                    ;;
                    'urma-qos')
                        COMPREPLY=( $(compgen -W '-n' -- ${cur}) )
                        return 0
                    ;;
                    '*')
                        return 0
                    ;;
                esac
            ;;
            'attach')
                case ${COMP_WORDS[2]} in
                    'memory')
                        COMPREPLY=( $(compgen -W '-n' -- ${cur}) )
                        return 0
                    ;;
                    '*')
                        return 0
                    ;;
                esac
            ;;

            'detach')
                case ${COMP_WORDS[2]} in
                    'memory')
                        COMPREPLY=( $(compgen -W '-n' -- ${cur}) )
                        return 0
                    ;;
                    '*')
                        return 0
                    ;;
                esac
            ;;
            '*')
                return 0
            ;;
        esac
        return 0
    fi

    if [[ ${COMP_WORDS[0]} == *ubsectl ]] && \
           [[ ${COMP_WORDS[1]} == display ]] && \
           [[ ${COMP_WORDS[2]} == memory ]] && \
           [[ "${cmd}" == '--type' || "${cmd}" == '-t' ]]; then

            COMPREPLY=( $(compgen -W 'node_borrow borrow_detail node_lend numa_status config' -- ${cur}) )
            return 0
    fi

    if [[ ${COMP_WORDS[0]} == *ubsectl ]] && \
           [[ ${COMP_WORDS[1]} == display ]] && \
           [[ ${COMP_WORDS[2]} == process-mem ]] && \
           [[ "${cmd}" == '--type' || "${cmd}" == '-t' ]]; then

            COMPREPLY=( $(compgen -W 'config' -- ${cur}) )
            return 0
    fi

    if [[ ${COMP_WORDS[0]} == *ubsectl ]] && \
           [[ ${COMP_WORDS[1]} == display ]] && \
           [[ ${COMP_WORDS[2]} == memory ]] && \
           [[ "${cmd}" == '--borrow-type' || "${cmd}" == '-bt' ]]; then

            COMPREPLY=( $(compgen -W 'fd numa share addr' -- ${cur}) )
            return 0
    fi

    if [[ ${COMP_WORDS[0]} == *ubsectl ]] && \
           [[ ${COMP_WORDS[1]} == display ]] && \
           [[ ${COMP_WORDS[2]} == topo ]] && \
           [[ "${cmd}" == '--type' || "${cmd}" == '-t' ]]; then

            COMPREPLY=( $(compgen -W 'cpu' -- ${cur}) )
            return 0
    fi

    if [[ ${COMP_WORDS[0]} == *ubsectl ]] && \
           [[ ${COMP_WORDS[1]} == delete ]] && \
           [[ ${COMP_WORDS[2]} == memory ]] && \
           [[ "${cmd}" == '--type' || "${cmd}" == '-t' ]]; then

            COMPREPLY=( $(compgen -W 'fd numa share addr' -- ${cur}) )
            return 0
    fi

    if [[ ${COMP_WORDS[0]} == *ubsectl ]] && \
           [[ ${COMP_WORDS[1]} == create ]] && \
           [[ ${COMP_WORDS[2]} == memory ]] && \
           [[ "${cmd}" == '--type' || "${cmd}" == '-t' ]]; then

            COMPREPLY=( $(compgen -W 'numa fd share' -- ${cur}) )
            return 0
    fi

if [[ ${COMP_WORDS[0]} == *ubsectl ]] && \
       [[ ${COMP_WORDS[1]} == create ]] && \
       [[ ${COMP_WORDS[2]} == urma-qos ]] && \
       [[ "${cmd}" == '--pri' || "${cmd}" == '-p' ]]; then

            COMPREPLY=( $(compgen -W '0 1' -- ${cur}) )
            return 0
    fi

}

complete -F _ubse_commond_completion ubsectl
complete -F _ubse_commond_completion ubsectl-ssu
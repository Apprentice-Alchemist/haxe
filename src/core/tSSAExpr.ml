open TType

type ssa_var
type region_id
type block_id = region_id * int
type block_call = block_id * ssa_var list

type local_id

type ssa_place = 
    | Local of local_id
    | Array of {
        array_var: ssa_var;
        index_var: ssa_var;
    }
    | InstanceField of {
        obj_var: ssa_var;
        ty: t;
        field: tclass_field;
    }
    | StaticField of {
        cl: tclass;
        field: tclass_field;
    }
    | DynamicField of {
        name: string;
    }

type ssa_const = 
    | TSsaInt of int32
    | TSsaBool of bool
    | TSsaString of string
    | TSsaNull of t

type func_ref =
    | SuperConstructor
    | StaticMethod of tclass * tclass_field
    | InstanceMethod of tclass * tparams * tclass_field (** `this` is passed as first argument **)
    | SuperMethod of tclass * tparams * tclass_field (** `super` is passed as first argument **)

type ssa_ins_pos = block_id * int

type ssa_ins = 
    | TLoad of ssa_place
    | TStore of ssa_place * ssa_var
    | TConst of ssa_const
    | TTypeVal of module_type
    | TBinop of Ast.binop * ssa_var * ssa_var
    | TCreateEnum of tenum * tenum_field * ssa_var list
    | TCreateObject of (string * ssa_var) list
    | TCreateArray of ssa_var list
    | TCall of func_ref * ssa_var list
    | TCallIndirect of {
        fun_ref: ssa_var;
        args: ssa_var list;
    }
    | TNew of tclass * tparams * ssa_var list
    | TSafeCast of ssa_var * module_type
    | TCast of ssa_var * t
    | TEnumParameter of ssa_var * tenum_field * int
    | TEnumIndex of ssa_var

    (* control flow *)

    | TThrow of ssa_var
    | TReturn of ssa_var option

    (* unstructured control-flow *)

    | TCondJump of {
        ssa_cond: ssa_var;
        if_block: block_call;
        else_block: block_call;
    }
    | TJump of block_call

    (* region based structured control-flow *)

    | TIf of ssa_var * region_id * region_id
    | TWhile of {
        cond: region_id;
        body: region_id;
    }
    | TDoWhile of {
        cond: region_id;
        body: region_id;
    }
    | TBreak
    (**
        Exit the current region and continue at the parent operation.
        Only allowed in while or do-while loops 
    *)
    | TContinue
    (**
        Continue execution at the next iteration of the loop.
        Only allowed in while or do-while loops 
    *)
    | TBlock of region_id
    | TTry of {
        body: region_id;
        catches: (tvar * region_id) list
    }

type block_kind =
    | Entry
    | Exit
    | Catch

type basic_block = {
    bb_kind: block_kind;
    bb_ins: ssa_ins array;
    bb_ins_pos: Globals.pos array list;
    bb_args: ssa_var list;
    bb_catch_block: block_id option;
}

type region = {
    reg_blocks: basic_block array;
}

type ssa_var_kind =
    | FunctionArg of int
    | BlockArg of block_id * int
    | Ins of ssa_ins_pos

type local_slot = {
	mutable l_name : string;
	mutable v_type : t;
	mutable l_kind : tvar_kind;
}

type function_cfg = {
    f_regions: region array;
    f_ssa_vars: ssa_var_kind array;
    f_entry_block: block_id;
    f_locals: tvar array;
}

(** Low Level SSA Code Generation: for use with LLVM/Cranelift/libgccjit/...  *)

module type LLSSACodeGen = sig
    type t
    type ty
    type value
    type place
    type basic_block

    module Builtin : sig
        type t

        val alloc_dynobj : t
        val dynobj_get : t
        val dynobj_set : t

        val alloc_array : t
        val array_get : t
        val array_set : t 
    end
    
    module Module: sig
      type t
      type fn_ref
      type data_ref

      val import_ttypeexr : t -> module_type -> data_ref
      val import_function : t -> tclass -> tclass_field -> fn_ref
      val import_static : t -> tclass -> tclass_field -> data_ref

      val declare_function : t -> string -> ty -> fn_ref
      val declare_data : t -> string -> ty -> data_ref
    end

    module FunctionBuilder: sig
        type t

        val append_block : t -> string -> basic_block
        val insert_block : t -> string -> basic_block -> basic_block
    end

    module Builder: sig
        type t

        val position_at_end : t -> basic_block -> unit

        val const : t -> ssa_const -> value

        val place_of_value : t -> value -> place
        val field_access : t -> place -> tfield_access -> place
        val place_of_enum_param : t -> place -> tenum_field -> int -> place
        val enum_index : t -> value -> value

        val load : t -> place -> value
        val store : t -> place -> value -> unit
        val copy : t -> place -> place -> unit
        (** equivalent to loading from one place and storing in the other,
        but may generate memcpy to avoid materializing struct types *)

        val add : t -> value -> value -> value
        val sub : t -> value -> value -> value
        val mul : t -> value -> value -> value
        val div : t -> value -> value -> value
        val modulo : t -> value -> value -> value

        val bool_and : t -> value -> value -> value
        val bool_or : t -> value -> value -> value

        val bit_and : t -> value -> value -> value
        val bit_or : t -> value -> value -> value
        val bit_xor : t -> value -> value -> value
        
        val shl : t -> value -> value -> value
        val shr : t -> value -> value -> value
        val ushr : t -> value -> value -> value

        val coerce : t -> value -> ty -> value
        val cast : t -> safe: bool -> value -> ty -> value

        val call : t -> value -> value list -> value

        val branch : t -> basic_block -> unit
        val cond_branch : t -> value -> basic_block -> basic_block -> unit
        val return : t -> value option -> unit
        val unreachable : t -> unit
        val throw : t -> value -> unit
    end
end

module LowerToLLSSA (CG: LLSSACodeGen) = struct
    type ctx = {
        fbuilder: CG.FunctionBuilder.t;
        builder: CG.Builder.t;
        break_block: CG.basic_block option;
        continue_block: CG.basic_block option;
        next_block: CG.basic_block option;
    }
    type lower_result = Place of CG.place | Value of CG.value | ControlFlow | Nothing
    let eval_to_place ctx = function
        | Place place -> place
        | Value v -> CG.Builder.place_of_value ctx.builder v
        | ControlFlow -> Globals.die "TODO" __LOC__
        | Nothing -> Globals.die "TODO" __LOC__

    let eval_to_value ctx = function
        | Place place -> CG.Builder.load ctx.builder place
        | Value v -> v
        | ControlFlow -> Globals.die "TODO" __LOC__
        | Nothing -> Globals.die "TODO" __LOC__
    let insert_block ctx name = match ctx.next_block with
        | Some b -> CG.FunctionBuilder.insert_block ctx.fbuilder name b
        | None -> CG.FunctionBuilder.append_block ctx.fbuilder name


  let rec lower_expr ctx e = begin
    match e.eexpr with
        | TLocal v -> Globals.die "TODO" __LOC__
        | TArray (e, idx) -> Globals.die "TODO" __LOC__
        | TBinop (op, a, b) -> Globals.die "TODO" __LOC__
        | TField (e, field) -> Globals.die "TODO" __LOC__
        | TTypeExpr ty -> Globals.die "TODO" __LOC__
        | TParenthesis e -> lower_expr ctx e
        | TObjectDecl fields -> Globals.die "TODO" __LOC__
        | TArrayDecl (elems) -> Globals.die "TODO" __LOC__
        | TCall (e, params) -> Globals.die "TODO" __LOC__
        | TNew (c, tl, params) -> Globals.die "TODO" __LOC__
        | TUnop (op, flag, e) -> Globals.die "TODO" __LOC__
        | TFunction f -> Globals.die "TODO" __LOC__
        | TVar (v, init_expr) ->
            Globals.die "TODO" __LOC__
        | TBlock exprs ->
            let rec loop = function 
                | [e] -> lower_expr ctx e
                | [] -> Nothing
                | e :: el -> ignore(lower_expr ctx e); loop el
            in loop exprs
        | TIf (cond, body, Some eelse) ->
            let cond_block = insert_block ctx "if.cond" in
            CG.Builder.branch ctx.builder cond_block;
            CG.Builder.position_at_end ctx.builder cond_block;
            let cond_result = eval_to_value ctx (lower_expr ctx cond) in
            let then_block = insert_block ctx "if.then" in
            let else_block = insert_block ctx "if.then" in
            let next_block = insert_block ctx "if.next" in
            CG.Builder.cond_branch ctx.builder cond_result else_block next_block;
            CG.Builder.position_at_end ctx.builder then_block;
            (match lower_expr { ctx with next_block = Some then_block} body with 
                | ControlFlow -> ()
                | _ -> CG.Builder.branch ctx.builder next_block
            );
            CG.Builder.position_at_end ctx.builder else_block;
            (match lower_expr { ctx with next_block = Some next_block} eelse with 
                | ControlFlow -> ()
                | _ -> CG.Builder.branch ctx.builder next_block
            );
            CG.Builder.position_at_end ctx.builder next_block;
            ControlFlow
        | TIf (cond, body, None) ->
            let cond_block = insert_block ctx "if.cond" in
            CG.Builder.branch ctx.builder cond_block;
            CG.Builder.position_at_end ctx.builder cond_block;
            let cond_result = eval_to_value ctx (lower_expr ctx cond) in
            let then_block = insert_block ctx "if.then" in
            let next = insert_block ctx "if.next" in
            CG.Builder.cond_branch ctx.builder cond_result then_block next;
            CG.Builder.position_at_end ctx.builder then_block;
            (match lower_expr { ctx with next_block = Some next} body with 
                | ControlFlow -> ()
                | _ -> CG.Builder.branch ctx.builder next
            );
            CG.Builder.position_at_end ctx.builder next;
            ControlFlow
        | TWhile (cond, body, while_flag) -> begin match while_flag with
            | NormalWhile ->
                let cond_block = insert_block ctx "while.cond" in
                CG.Builder.branch ctx.builder cond_block;
                CG.Builder.position_at_end ctx.builder cond_block;
                let cond_result = eval_to_value ctx (lower_expr ctx cond) in
                let body_block = insert_block ctx "while.body" in
                let next = insert_block ctx "while.next" in
                CG.Builder.cond_branch ctx.builder cond_result body_block next;
                CG.Builder.position_at_end ctx.builder body_block;
                (match lower_expr { ctx with
                    break_block = Some next;
                    continue_block = Some cond_block;
                    next_block = Some next
                } body with 
                    | ControlFlow -> ()
                    | _ -> CG.Builder.branch ctx.builder cond_block
                );
                CG.Builder.position_at_end ctx.builder next;
                ControlFlow
            | DoWhile ->
                let body_block = insert_block ctx "while.body" in
                let cond_block = insert_block ctx "while.cond" in
                let next = insert_block ctx "while.next" in

                CG.Builder.branch ctx.builder body_block;
    
                CG.Builder.position_at_end ctx.builder body_block;
                (match lower_expr { ctx with
                    break_block = Some next;
                    continue_block = Some cond_block;
                    next_block = Some next
                } body with 
                    | ControlFlow -> ()
                    | _ -> CG.Builder.branch ctx.builder cond_block
                );

                CG.Builder.position_at_end ctx.builder cond_block;
                let cond_result = eval_to_value ctx (lower_expr ctx cond) in
                CG.Builder.cond_branch ctx.builder cond_result body_block next;

                CG.Builder.position_at_end ctx.builder next;
                ControlFlow
        end
        | TSwitch s -> Globals.die "TODO" __LOC__
        | TTry (e, _catches) -> lower_expr ctx e
        | TReturn e ->
            let e = Option.map (fun e -> eval_to_value ctx (lower_expr ctx e)) e in
            CG.Builder.return ctx.builder e;
            ControlFlow
        | TBreak -> 
            let block = Option.get ctx.break_block in
            CG.Builder.branch ctx.builder block;
            ControlFlow
        | TContinue -> 
            let block = Option.get ctx.continue_block in
            CG.Builder.branch ctx.builder block;
            ControlFlow
        | TThrow e ->
            let e = eval_to_value ctx (lower_expr ctx e) in
            CG.Builder.throw ctx.builder e;
            ControlFlow
        | TCast (e, ty) ->
            let e = eval_to_value ctx (lower_expr ctx e) in
            (match ty with
                | Some _ -> Globals.die "TODO" __LOC__
                | None -> Globals.die "TODO" __LOC__)
        | TMeta (_, e) -> lower_expr ctx e
        | TEnumParameter (e, field, idx) ->
            let e = lower_expr ctx e in
            let place = eval_to_place ctx e in
            Place (CG.Builder.place_of_enum_param ctx.builder place field idx)
        | TEnumIndex e -> Value (CG.Builder.enum_index ctx.builder (eval_to_value ctx (lower_expr ctx e)))
        | TIdent s -> Error.abort ("Unknown identifier : " ^ s) e.epos
        | _ -> Globals.die "TODO" __LOC__
  end
end
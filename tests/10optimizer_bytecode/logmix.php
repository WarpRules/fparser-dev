<?php
foreach(['','2','10'] as $outer)
  foreach(['m'=>'*', 'd'=>'/'] as $muldiv => $muldiv_sym)
   foreach(['','2','10'] as $inner)
    foreach([''=>'exp(1)', '2'=>'2', '10'=>'10'] as $inner=>$inner_exp)
     foreach([''=>'1','2'=>'2'] as $f)
    {
      $code = <<<EOF
T=d f ld
V=x
R=1,11,1
F=log{$outer}(x{$muldiv_sym}log{$inner}({$inner_exp}))/$f
EOF;
      $name = "log{$outer}_{$muldiv}log{$inner}_{$inner}";
      if($f!='1') $name .= 'h';
      file_put_contents($name, "$code\n");
    }
